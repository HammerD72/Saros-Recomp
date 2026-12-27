// shader_code: copies the PS5 shader programs that a pipeline list names out of an Unreal Engine 5
// game's own IoStore containers, into the code store that the Kyty renderer reads at start.
//
// SPDX-License-Identifier: GPL-3.0-or-later
//
// A program of its own, because it links the ooz Oodle decoder (GPL-3.0-or-later). It exchanges
// files with the launcher and the renderer and shares no code with them.
//
//   shader_code <paks folder> <output .code> <list .kpm> [<list .kpm> ...]
//
// Exit code: 0 the store is ready (also when nothing was missing), 1 arguments, 2 no readable
// container, 3 the store cannot be written.
//
// The store is "KTYCODE1", then records: XXH3-64 of the program (u64), its length in 32-bit words
// (u32), the size of the zstd frame that follows (u32). A record with hash 0 holds the listed
// programs that the game files do not contain, so that the renderer does not search them again.
#define XXH_INLINE_ALL
#include "xxhash.h"
#include <zstd.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

int Kraken_Decompress(const unsigned char* src, size_t src_len, unsigned char* dst, size_t dst_len);

namespace fs = std::filesystem;
using Bytes = std::vector<uint8_t>;

namespace {

constexpr char     kStoreMagic[9] = "KTYCODE1";
constexpr uint32_t kMissingMark = 0xffffffffu, kMissingVersion = 2;
constexpr uint64_t kMaxChunk = 64u << 20;
constexpr size_t   kDecoderSlack = 64;  // ooz writes past the end of its output.

template <typename T>
bool Load(const Bytes& from, uint64_t at, T& value) {
    if (at > from.size() || from.size() - at < sizeof(T)) return false;
    std::memcpy(&value, from.data() + at, sizeof(T));
    return true;
}

uint64_t BigEndian40(const uint8_t* p) {
    uint64_t value = 0;
    for (int i = 0; i < 5; ++i) value = value << 8 | p[i];
    return value;
}

uint64_t LittleEndian(const uint8_t* p, int bytes) {
    uint64_t value = 0;
    for (int i = bytes; i-- > 0;) value = value << 8 | p[i];
    return value;
}

bool ReadWhole(const fs::path& path, Bytes& out) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) return false;
    out.resize(static_cast<size_t>(in.tellg()));
    in.seekg(0);
    in.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(out.size()));
    return static_cast<bool>(in);
}

bool Oodle(const uint8_t* packed, size_t size, Bytes& out, uint64_t raw_size) {
    if (size == 0 || raw_size == 0 || raw_size > kMaxChunk) return false;
    out.resize(raw_size + kDecoderSlack);
    const bool done = Kraken_Decompress(packed, size, out.data(), raw_size) == static_cast<int>(raw_size);
    out.resize(raw_size);
    return done;
}

// One .utoc with its .ucas partitions.
class Container {
public:
    struct Chunk {
        std::string id;
        uint64_t    offset, length;
        uint8_t     type;
    };
    std::vector<Chunk> chunks;

    bool Open(const fs::path& toc_path) {
        toc_path_ = toc_path;
        if (!ReadWhole(toc_path, toc_) || toc_.size() < 144 || std::memcmp(toc_.data(), "-==--==--==--==-", 16) != 0) return false;
        const uint8_t version = toc_[16], flags = toc_[80];
        uint32_t header, count, block_bytes, methods, name_bytes, seeds, unhashed;
        Load(toc_, 20, header), Load(toc_, 24, count), Load(toc_, 28, block_count_), Load(toc_, 32, block_bytes);
        Load(toc_, 36, methods), Load(toc_, 40, name_bytes), Load(toc_, 44, block_size_), Load(toc_, 52, partitions_);
        Load(toc_, 84, seeds), Load(toc_, 88, partition_size_), Load(toc_, 96, unhashed);
        if (version < 3 || version > 8 || (flags & 2) != 0 || block_bytes != 12 || block_size_ == 0) return false;
        if (partitions_ <= 1 || partition_size_ == 0) partition_size_ = UINT64_MAX;
        const uint64_t ids = header, spans = ids + uint64_t{count} * 12;
        blocks_ = spans + uint64_t{count} * 10 + (version >= 4 ? uint64_t{seeds} * 4 : 0) + (version >= 5 ? uint64_t{unhashed} * 4 : 0);
        const uint64_t names = blocks_ + uint64_t{block_count_} * 12;
        if (names + uint64_t{methods} * name_bytes > toc_.size()) return false;
        methods_ = {"None"};
        for (uint32_t i = 0; i < methods; ++i) {
            const auto* name = reinterpret_cast<const char*>(toc_.data() + names + uint64_t{i} * name_bytes);
            methods_.emplace_back(name, strnlen(name, name_bytes));
        }
        for (uint32_t i = 0; i < count; ++i) {
            const auto* id = toc_.data() + ids + uint64_t{i} * 12;
            const auto* span = toc_.data() + spans + uint64_t{i} * 10;
            chunks.push_back({std::string(reinterpret_cast<const char*>(id), 12), BigEndian40(span), BigEndian40(span + 5), id[11]});
        }
        return true;
    }

    bool Read(const Chunk& chunk, Bytes& out) {
        out.clear();
        if (chunk.length > kMaxChunk) return false;
        const uint64_t skip = chunk.offset % block_size_;
        Bytes          packed, raw;
        for (uint64_t block = chunk.offset / block_size_; out.size() < skip + chunk.length; ++block) {
            if (block >= block_count_) return false;
            const auto*    entry = toc_.data() + blocks_ + block * 12;
            const uint64_t at = LittleEndian(entry, 5), packed_size = LittleEndian(entry + 5, 3), raw_size = LittleEndian(entry + 8, 3);
            const uint8_t  method = entry[11];
            if (raw_size == 0 || method >= methods_.size() || !ReadAt(at, method == 0 ? raw_size : packed_size, packed)) return false;
            if (method == 0) {
                out.insert(out.end(), packed.begin(), packed.end());
            } else if (methods_[method] == "Oodle" && Oodle(packed.data(), packed.size(), raw, raw_size)) {
                out.insert(out.end(), raw.begin(), raw.end());
            } else {
                return false;
            }
        }
        out.erase(out.begin(), out.begin() + static_cast<std::ptrdiff_t>(skip));
        out.resize(chunk.length);
        return true;
    }

private:
    bool ReadAt(uint64_t at, uint64_t size, Bytes& out) {
        const uint64_t partition = at / partition_size_;
        auto&          file = files_[partition];
        if (!file) {
            auto path = toc_path_;
            path.replace_extension(".ucas");
            if (partition != 0) path.replace_filename(toc_path_.stem().wstring() + L"_s" + std::to_wstring(partition) + L".ucas");
            file = std::make_unique<std::ifstream>(path, std::ios::binary);
        }
        file->clear();
        file->seekg(static_cast<std::streamoff>(at % partition_size_));
        out.resize(size);
        file->read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(size));
        return static_cast<bool>(*file);
    }

    fs::path                                           toc_path_;
    Bytes                                              toc_;
    uint64_t                                           blocks_ = 0, partition_size_ = 0;
    uint32_t                                           block_count_ = 0, block_size_ = 0, partitions_ = 0;
    std::vector<std::string>                           methods_;
    std::map<uint64_t, std::unique_ptr<std::ifstream>> files_;
};

// Calls found(shaders) with the unpacked bytes of every shader group of the container's libraries.
template <typename Found>
uint32_t ForEachShaderGroup(Container& container, Found&& found) {
    constexpr uint8_t kLibrary = 8, kGroup = 9;  // EIoChunkType::ShaderCodeLibrary and ShaderCode
    std::unordered_map<std::string, const Container::Chunk*> groups;
    for (const auto& chunk : container.chunks)
        if (chunk.type == kGroup) groups.emplace(chunk.id, &chunk);
    uint32_t unread = 0;
    Bytes    library, packed, raw;
    for (const auto& chunk : container.chunks) {
        if (chunk.type != kLibrary || !container.Read(chunk, library)) continue;
        // Version, then arrays (u32 count and elements): shader map hashes, shader hashes, group chunk
        // ids, shader maps, shaders, groups, indices.
        constexpr uint32_t element[] = {20, 20, 12, 8, 8, 16};
        uint64_t           at = 4, start[6] = {};
        uint32_t           version = 0, count[6] = {};
        bool               valid = Load(library, 0, version) && version == 1;
        for (int i = 0; valid && i < 6; ++i) {
            valid = Load(library, at, count[i]);
            start[i] = at + 4;
            at = start[i] + uint64_t{count[i]} * element[i];
            valid = valid && at <= library.size();
        }
        if (!valid || count[2] != count[5]) continue;
        for (uint32_t i = 0; i < count[5]; ++i) {
            const auto group = groups.find(std::string(reinterpret_cast<const char*>(library.data() + start[2] + uint64_t{i} * 12), 12));
            uint32_t   raw_size = 0, packed_size = 0;
            Load(library, start[5] + uint64_t{i} * 16 + 8, raw_size);
            Load(library, start[5] + uint64_t{i} * 16 + 12, packed_size);
            if (group == groups.end() || !container.Read(*group->second, packed) || packed.size() != packed_size) ++unread;
            else if (packed_size == raw_size) found(packed);
            else if (Oodle(packed.data(), packed.size(), raw, raw_size)) found(raw);
            else ++unread;
        }
    }
    return unread;
}

// Calls found(program) for the machine code of every compiled shader in the bytes. The code ends in a
// "barefoot" footer that records how long the parts in front of it are.
template <typename Found>
void ForEachProgram(const Bytes& bytes, Found&& found) {
    const std::string_view text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    const auto             align = [](uint64_t value) { return (value + 15) & ~uint64_t{15}; };
    for (size_t at = text.find("barefoot"); at != std::string_view::npos; at = text.find("barefoot", at + 1)) {
        uint32_t kind, code, constants, extra;
        if (!Load(bytes, at + 16, kind) || !Load(bytes, at + 20, code) || !Load(bytes, at + 24, constants) || !Load(bytes, at + 28, extra)) break;
        const uint64_t program = align(code) + constants, before = align(program) + align(extra);
        if (kind == 1 && code != 0 && program % 4 == 0 && before <= at) found(bytes.data() + at - before, program);
    }
}

bool ReadList(const fs::path& path, std::set<uint64_t>& hashes) {
    Bytes bytes;
    if (!ReadWhole(path, bytes)) return false;
    const std::string_view text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    if (!text.starts_with("# kyty pipeline manifest v1")) return false;
    for (const std::string_view key : {" code=", " back="})
        for (size_t at = text.find(key); at != std::string_view::npos; at = text.find(key, at + 1))
            if (const auto hash = std::strtoull(std::string(text.substr(at + key.size(), 16)).c_str(), nullptr, 16)) hashes.insert(hash);
    return true;
}

void Append(Bytes& store, uint64_t hash, const void* data, size_t size) {
    Bytes frame(ZSTD_compressBound(size));
    frame.resize(ZSTD_compress(frame.data(), frame.size(), data, size, 3));
    const uint32_t sizes[2] = {static_cast<uint32_t>(size / 4), static_cast<uint32_t>(frame.size())};
    const auto     put = [&](const void* from, size_t bytes) { store.insert(store.end(), static_cast<const uint8_t*>(from), static_cast<const uint8_t*>(from) + bytes); };
    put(&hash, 8), put(sizes, 8), put(frame.data(), frame.size());
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
    if (argc < 4) {
        std::fprintf(stderr, "usage: shader_code <paks folder> <output .code> <list .kpm> [<list .kpm> ...]\n");
        return 1;
    }
    const auto         start = std::chrono::steady_clock::now();
    const fs::path     folder = argv[1], output = argv[2];
    std::set<uint64_t> listed, missing;
    for (int i = 3; i < argc; ++i)
        if (!ReadList(argv[i], listed)) std::fprintf(stderr, "shader_code: %ls is no pipeline list\n", argv[i]);
    if (listed.empty()) return 1;

    // Keep the valid records of an existing store; the renderer adds what it meets in play.
    Bytes              store, old;
    std::set<uint64_t> searched;
    missing = listed;
    store.assign(kStoreMagic, kStoreMagic + 8);
    if (ReadWhole(output, old) && old.size() >= 8 && std::memcmp(old.data(), kStoreMagic, 8) == 0) {
        uint64_t hash;
        uint32_t words, size;
        for (uint64_t at = 8; Load(old, at, hash) && Load(old, at + 8, words) && Load(old, at + 12, size) && words != 0 && size <= old.size() - at - 16; at += 16 + size) {
            if (hash != 0) {
                missing.erase(hash);
                store.insert(store.end(), old.begin() + static_cast<std::ptrdiff_t>(at), old.begin() + static_cast<std::ptrdiff_t>(at + 16 + size));
                continue;
            }
            std::vector<uint32_t> mark(words);
            searched.clear();
            if (ZSTD_decompress(mark.data(), mark.size() * 4, old.data() + at + 16, size) == mark.size() * 4 && words >= 2 && mark[0] == kMissingMark && mark[1] == kMissingVersion)
                for (size_t i = 2; i + 1 < mark.size(); i += 2) searched.insert(mark[i] | uint64_t{mark[i + 1]} << 32);
        }
    }
    // The renderer writes the same mark, but it cannot unpack Oodle. A file next to the store says that this program searched.
    auto       note = output;
    note += L".searched";
    const bool complete = fs::exists(note) && std::includes(searched.begin(), searched.end(), missing.begin(), missing.end());
    if (missing.empty() || complete) {
        std::printf("shader_code: nothing to add, %zu of %zu listed shaders are stored\n", listed.size() - missing.size(), listed.size());
        return 0;
    }

    uint32_t        containers = 0, unread = 0;
    uint64_t        programs = 0;
    const size_t    before = missing.size();
    std::error_code error;
    for (const auto& file : fs::directory_iterator(folder, error)) {
        Container container;
        if (file.path().extension() != L".utoc" || !container.Open(file.path())) continue;
        ++containers;
        unread += ForEachShaderGroup(container, [&](const Bytes& shaders) {
            ForEachProgram(shaders, [&](const uint8_t* program, size_t size) {
                ++programs;
                const auto hash = XXH3_64bits(program, size);
                if (missing.erase(hash) != 0) Append(store, hash, program, size);
            });
        });
    }
    if (containers == 0) {
        std::fprintf(stderr, "shader_code: no readable container in %ls\n", folder.c_str());
        return 2;
    }
    std::vector<uint32_t> mark{kMissingMark, kMissingVersion};
    for (const auto hash : missing) mark.push_back(static_cast<uint32_t>(hash)), mark.push_back(static_cast<uint32_t>(hash >> 32));
    Append(store, 0, mark.data(), mark.size() * 4);

    auto staging = output;
    staging += L".new";
    fs::create_directories(output.parent_path(), error);
    {
        std::ofstream out(staging, std::ios::binary);
        out.write(reinterpret_cast<const char*>(store.data()), static_cast<std::streamsize>(store.size()));
        if (!out) return 3;
    }
    fs::rename(staging, output, error);
    if (error) return 3;
    std::ofstream(note, std::ios::binary) << "shader_code 1\n";
    std::printf("shader_code: added %zu shaders, %zu of %zu listed are stored; %llu programs in %u containers, %u groups unread, %.1f s\n", before - missing.size(),
                listed.size() - missing.size(), listed.size(), static_cast<unsigned long long>(programs), containers, unread,
                std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count());
    return 0;
}
