// libScePsml_debug.prx for Saros: lets the game's own plugin for the upscaler of the PS5 Pro run, and hands each of its requests to the
// renderer, which has DLSS and FSR for them.
//
// Saros contains Sony's Unreal plugin for PSSR.  The library of the runtime refuses its first call, so the game never uses the plugin.
// This one answers the calls instead.  It does no scaling itself: it writes the request into the game's command buffer, in the form that
// the renderer already understands (graphics/guest_gpu/pssr.h and renderer/renderPssr.cpp there).
//
// The layouts of the parameters, most checks and the packet come from src/libs/libPsml.cpp of KytyPS5 (https://github.com/yumlevi/KytyPS5,
// c22fa47, GPL-2.0).  That the console can stay a normal PS5 for everything else is an idea from Archstone
// (https://github.com/FateController/Archstone, GPL-2.0).
//
// License: GPL-2.0.  See README.md for the way to build it.

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <unordered_map>

#define GUEST __attribute__((sysv_abi)) // the game calls with the rules of its own system
#define EXPORT extern "C"               // psml.def gives the functions the names that the game's loader looks for

namespace {

constexpr int OK                        = 0;
constexpr int NOT_INITIALIZED           = static_cast<int>(0x8a810001u);
constexpr int ALREADY_INITIALIZED       = static_cast<int>(0x8a810002u);
constexpr int TOO_MANY_CONTEXTS         = static_cast<int>(0x8a810004u);
constexpr int INVALID_CONTEXT           = static_cast<int>(0x8a810005u);
constexpr int COMMAND_BUFFER_FULL       = static_cast<int>(0x8a810006u);
constexpr int COMMAND_BUFFER_BAD        = static_cast<int>(0x8a810007u);
constexpr int INSUFFICIENT_BUFFER       = static_cast<int>(0x8a810008u);
constexpr int ARGUMENT_NULL             = static_cast<int>(0x8a810009u);
constexpr int TEXTURE_NULL              = static_cast<int>(0x8a81000au);
constexpr int INVALID_PARAMETER         = static_cast<int>(0x8a81000du);
constexpr int UNSUPPORTED_RENDER_SIZE   = static_cast<int>(0x8a81000eu);
constexpr int NOT_TRINITY_MODE          = static_cast<int>(0x8a810012u);
constexpr int UNSUPPORTED_OUTPUT_SIZE   = static_cast<int>(0x8a810013u);
constexpr int INVALID_SHARED_RESOURCES  = static_cast<int>(0x8a810014u);
constexpr int TOO_MANY_SHARED_RESOURCES = static_cast<int>(0x8a810015u);
constexpr int MFSR2_NOT_INITIALIZED     = static_cast<int>(0x8a8a0001u);
constexpr int MFSR2_NOT_AVAILABLE       = static_cast<int>(0x8a8a0012u);

constexpr uint64_t BLOCK_SIZE   = 0x200000;
constexpr size_t   MAX_CONTEXTS = 4;

// ---------------------------------------------------------------------------------------------------------------- what the renderer reads

struct Request {
	uint32_t output[8];
	uint32_t input[8];
	uint32_t width;
	uint32_t height;
	uint32_t depth[8];
	uint32_t motion[8];
	uint32_t exposure[8];
	uint64_t context;
	uint32_t x;
	uint32_t y;
	float    jitter[2];
	float    motion_scale[2];
	float    pre_exposure;
	uint32_t flags;
};
static_assert(sizeof(Request) == 208);

enum RequestFlags : uint32_t { ReverseDepth = 1, AutoExposure = 2, Reset = 4, SpatialOnly = 8 };

constexpr uint32_t PACKET_DWORDS = 1 + sizeof(Request) / 4;
constexpr uint32_t PACKET_KIND   = 0x1b; // R_PSSR in the renderer's pm4.h

// A command that a real graphics card skips, with a number that tells the renderer what follows.
constexpr uint32_t PacketHeader(uint32_t dwords, uint32_t kind) {
	return 0xC0000000u | (((dwords - 2u) & 0x3fffu) << 16u) | (0x10u << 8u) | (kind << 2u);
}

// ------------------------------------------------------------------------------------------------------------------ what the game hands over

struct Requirements {
	uint64_t block_size;
	uint64_t alignment;
	uint64_t block_count;
};

struct Block {
	uint64_t offset;
	uint64_t size;
};

struct Memory {
	uint32_t     profile;
	uint32_t     flags;
	const Block* blocks;
	uint64_t     block_count;
};

struct SharedParameters {
	Memory   memory;
	uint64_t virtual_address;
};

struct ContextParameters {
	Memory      memory;
	uint16_t    width;
	uint16_t    height;
	uint32_t    reserved;
	const void* depth_copy;
	const void* motion_copy;
	const char* name;
	void*       shared;
};
static_assert(offsetof(ContextParameters, width) == 0x18);
static_assert(offsetof(ContextParameters, shared) == 0x38);

struct DispatchParameters {
	const uint32_t* output;
	const uint32_t* color;
	const uint32_t* motion;
	const uint32_t* previous_depth;
	const uint32_t* depth;
	const uint32_t* exposure;
	uint8_t         unused0[0x34];
	float           pre_exposure;
	uint8_t         unused1[0x88];
	uint32_t        width;
	uint32_t        height;
	uint32_t        x;
	uint32_t        y;
	float           jitter[2];
	float           motion_scale[2];
	float           motion_offset[2];
	float           motion_gamma;
	uint8_t         reset;
	uint32_t        flags;
	const void*     vr_lookup;
};
static_assert(offsetof(DispatchParameters, pre_exposure) == 0x64);
static_assert(offsetof(DispatchParameters, width) == 0xf0);
static_assert(offsetof(DispatchParameters, vr_lookup) == 0x128);

enum DispatchFlags : uint32_t { ViewDepth = 1u << 14, PassThrough = 1u << 31 }; // 1 << 15 and 1 << 16 are the renderer's flags 1 and 2

struct CommandSpace {
	uint32_t* cmd;
	uint32_t  dwords;
};

// ---------------------------------------------------------------------------------------------------------------------------------- state

struct Shared {
	uint32_t contexts = 0;
};

struct Context {
	uint32_t width;
	uint32_t height;
	Shared*  shared;
	uint32_t number; // 1 to 4: what the renderer knows it by, so a new one takes over what the renderer kept for an old one
	bool     fresh = true; // no request yet: there is no history that fits
};

std::mutex                                                g_mutex;
bool                                                      g_open        = false; // the game may use its plugin
bool                                                      g_initialized = false;
std::unique_ptr<Shared>                                   g_shared;
std::unordered_map<const void*, std::unique_ptr<Context>> g_contexts;

template <typename... Args>
void Say(const char* format, Args... args) {
	static std::atomic<int> lines {0};
	if (lines.fetch_add(1) < 200) {
		if constexpr (sizeof...(args) == 0) {
			std::fputs(format, stderr);
		} else {
			std::fprintf(stderr, format, args...);
		}
		std::fflush(stderr);
	}
}

int CheckContext(const void* context) {
	if (!g_initialized) {
		return NOT_INITIALIZED;
	}
	return g_contexts.contains(context) ? OK : INVALID_CONTEXT;
}

// Sony's model lies in up to 390 MB of the game's memory.  Ours does not lie there at all, so one block is asked for, the least.
uint64_t SharedBlocks(uint32_t profile) {
	return profile <= 2 ? 1 : 0;
}

int CreateContext(void** out, const Memory* memory, uint32_t width, uint32_t height, void* shared, bool use_shared) {
	std::lock_guard lock(g_mutex);
	if (!g_initialized) {
		return NOT_INITIALIZED;
	}
	if (out == nullptr || memory == nullptr || memory->blocks == nullptr) {
		return ARGUMENT_NULL;
	}
	if (memory->profile > 2) {
		return INVALID_PARAMETER;
	}
	if (memory->block_count == 0) {
		return INSUFFICIENT_BUFFER;
	}
	if (width == 0 || height == 0 || width > 16384 || height > 16384) {
		return UNSUPPORTED_OUTPUT_SIZE;
	}
	if (use_shared && (!g_shared || shared != g_shared.get())) {
		return INVALID_SHARED_RESOURCES;
	}
	if (g_contexts.size() == MAX_CONTEXTS) {
		return TOO_MANY_CONTEXTS;
	}
	uint32_t number = 1;
	while (std::ranges::any_of(g_contexts, [&](const auto& known) { return known.second->number == number; })) {
		number++;
	}
	auto  record = std::make_unique<Context>(Context {width, height, use_shared ? g_shared.get() : nullptr, number});
	auto* handle = record.get();
	g_contexts.emplace(handle, std::move(record));
	if (handle->shared != nullptr) {
		handle->shared->contexts++;
	}
	*out = handle;
	Say("[psml] context for %ux%u\n", width, height);
	return OK;
}

#ifdef PSML_TUNE
// For tests only: KYTY_PSSR_TUNE names a text file that is read again whenever it changes, with eight numbers: factors for the jitter (x, y)
// and for the motion (x, y), flags to set, flags to clear, a factor for the pre-exposure, and 1 to leave the exposure texture out.
void Tune(Request& request) {
	static char     path[512] {};
	static bool     there = GetEnvironmentVariableA("KYTY_PSSR_TUNE", path, sizeof(path)) != 0;
	static uint64_t seen  = 0;
	static float    f[6] {1, 1, 1, 1, 1, 0};
	static unsigned set = 0, clear = 0;
	if (!there) {
		return;
	}
	WIN32_FILE_ATTRIBUTE_DATA info {};
	if (GetFileAttributesExA(path, GetFileExInfoStandard, &info)) {
		const uint64_t at = uint64_t {info.ftLastWriteTime.dwHighDateTime} << 32u | info.ftLastWriteTime.dwLowDateTime;
		if (at != seen) {
			if (FILE* file = std::fopen(path, "r"); file != nullptr) {
				float    g[6] {1, 1, 1, 1, 1, 0};
				unsigned s = 0, c = 0;
				if (std::fscanf(file, "%f %f %f %f %u %u %f %f", &g[0], &g[1], &g[2], &g[3], &s, &c, &g[4], &g[5]) == 8) {
					std::copy_n(g, 6, f);
					set   = s;
					clear = c;
					seen  = at;
					Say("[psml] tune: jitter %g %g motion %g %g set %u clear %u pre-exposure %g no exposure texture %g\n", g[0], g[1], g[2],
					    g[3], s, c, g[4], g[5]);
				}
				std::fclose(file);
			}
		}
	}
	request.jitter[0] *= f[0];
	request.jitter[1] *= f[1];
	request.motion_scale[0] *= f[2];
	request.motion_scale[1] *= f[3];
	request.pre_exposure *= f[4];
	if (f[5] != 0) {
		std::memset(request.exposure, 0, sizeof(request.exposure));
	}
	request.flags = (request.flags | set) & ~clear;
}
#endif

void CopyDescriptor(uint32_t (&out)[8], const uint32_t* from) {
	if (from != nullptr) {
		std::memcpy(out, from, sizeof(out));
	}
}

int Dispatch(const void* context, const CommandSpace* space, const DispatchParameters* params) {
	std::lock_guard lock(g_mutex);
	if (const int error = CheckContext(context); error != OK) {
		return error;
	}
	if (space == nullptr || params == nullptr || space->cmd == nullptr) {
		return ARGUMENT_NULL;
	}
	if (space->dwords < PACKET_DWORDS) {
		return COMMAND_BUFFER_FULL;
	}
	if (space->dwords > 0x4001) {
		return COMMAND_BUFFER_BAD;
	}
	if (params->output == nullptr || params->color == nullptr) {
		return TEXTURE_NULL;
	}
	if (params->width == 0 || params->height == 0) {
		return UNSUPPORTED_RENDER_SIZE;
	}
	Request request {};
	CopyDescriptor(request.output, params->output);
	CopyDescriptor(request.input, params->color);
	CopyDescriptor(request.depth, params->depth);
	CopyDescriptor(request.motion, params->motion);
	CopyDescriptor(request.exposure, params->exposure);
	request.width        = params->width;
	request.height       = params->height;
	auto& record         = *g_contexts.at(context);
	request.context      = record.number;
	request.x            = params->x;
	request.y            = params->y;
	request.pre_exposure = params->pre_exposure == 0.0f ? 1.0f : params->pre_exposure;
	std::copy_n(params->jitter, 2, request.jitter);
	std::copy_n(params->motion_scale, 2, request.motion_scale);
	request.flags = (params->flags >> 15u) & (ReverseDepth | AutoExposure);
	if (params->reset != 0 || record.fresh) {
		request.flags |= Reset;
	}
	// Forms of motion and depth that the renderer cannot read: then it scales this picture without the ones before it.
	if ((params->flags & (ViewDepth | PassThrough)) != 0 || params->vr_lookup != nullptr ||
	    (params->motion_gamma != 0.0f && params->motion_gamma != 1.0f) || params->motion_offset[0] != 0.0f ||
	    params->motion_offset[1] != 0.0f) {
		request.flags |= SpatialOnly;
	}
#ifdef PSML_TUNE
	Tune(request);
#endif
	static uint32_t last_flags = ~0u;
	if (const uint32_t flags = request.flags & ~Reset; flags != last_flags) {
		Say("[psml] request: %ux%u, flags %x, jitter %g %g, motion scale %g %g, exposure %g\n", request.width, request.height, request.flags,
		    request.jitter[0], request.jitter[1], request.motion_scale[0], request.motion_scale[1], request.pre_exposure);
		last_flags = flags;
	}
	space->cmd[0] = PacketHeader(space->dwords, PACKET_KIND);
	std::memcpy(space->cmd + 1, &request, sizeof(request));
	std::memset(space->cmd + PACKET_DWORDS, 0, (space->dwords - PACKET_DWORDS) * sizeof(uint32_t));
	record.fresh = false;
	return OK;
}

// -------------------------------------------------------------------------------------------------------------------- opening the plugin

// The plugin asks "is this a PS5 Pro?" once, at the beginning of its start function, and leaves if it is not.  The whole game shares that
// answer (quality profile, name of the graphics card, 120 Hz), so a yes for everybody would change far more than the upscaler.  Instead the
// one conditional jump after the question becomes an unconditional one, in memory only, and only if the code around it is the known one:
//     call IsTrinity / test al, al / jnz start / ... / start: mov edi, 0x137 (the number of this library) / call sceSysmoduleLoadModule
bool OpenPlugin(uint8_t* const base) {
	const auto* dos     = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
	const auto* nt      = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
	const auto* section = IMAGE_FIRST_SECTION(nt);
	uint8_t*    jump    = nullptr;
	int         places  = 0;
	for (unsigned i = 0; i < nt->FileHeader.NumberOfSections; i++) {
		if ((section[i].Characteristics & IMAGE_SCN_MEM_EXECUTE) == 0 || section[i].Misc.VirtualSize < 0x100000) {
			continue; // the game's code, not the small helpers of the converter
		}
		uint8_t* const code = base + section[i].VirtualAddress;
		const size_t   end  = section[i].Misc.VirtualSize - 64;
		for (size_t offset = 64; offset < end;) {
			auto* start = static_cast<uint8_t*>(std::memchr(code + offset, 0xbf, end - offset));
			if (start == nullptr) {
				break;
			}
			offset = static_cast<size_t>(start - code) + 1;
			if (start[1] != 0x37 || start[2] != 0x01 || start[3] != 0 || start[4] != 0 || start[5] != 0xe8) {
				continue;
			}
			for (int back = 8; back < 60; back++) {
				uint8_t* const at = start - back;
				if (at[0] == 0x75 && at[1] == back - 2 && at[-1] == 0xc0 && at[-2] == 0x84 && at[-7] == 0xe8) {
					jump = at;
					places++;
				}
			}
		}
	}
	if (places != 1) {
		Say("[psml] the start of the game's upscaler plugin was found %d times: the game keeps its own upscaler\n", places);
		return false;
	}
	DWORD old = 0;
	if (!VirtualProtect(jump, 1, PAGE_EXECUTE_READWRITE, &old)) {
		Say("[psml] the game's code cannot be changed (error %lu): the game keeps its own upscaler\n", GetLastError());
		return false;
	}
	*jump = 0xeb;
	VirtualProtect(jump, 1, old, &old);
	FlushInstructionCache(GetCurrentProcess(), jump, 1);
	Say("[psml] the game may use its upscaler plugin\n");
	return true;
}

} // namespace

// The renderer calls this as soon as DLSS or FSR really runs, and that is before the game starts its plugin.  Without this call the plugin
// stays closed and the game uses its own upscaler: with another graphics card, with a driver that is too old, without NVIDIA's file, or with
// a renderer that does not know this library.  Plain scaling would look much worse than the game's own upscaler.
extern "C" __declspec(dllexport) void KytyUpscalerReady() {
	std::lock_guard lock(g_mutex);
	if (!g_open) {
		g_open = OpenPlugin(reinterpret_cast<uint8_t*>(GetModuleHandleW(nullptr)));
	}
}

// ------------------------------------------------------------------------------------------------------------ the functions that Saros calls

EXPORT GUEST int scePsmlMfsrInit() {
	std::lock_guard lock(g_mutex);
	if (!g_open) {
		return NOT_TRINITY_MODE;
	}
	if (g_initialized) {
		return ALREADY_INITIALIZED;
	}
	g_initialized = true;
	return OK;
}

EXPORT GUEST int scePsmlMfsrGetSharedResourcesInitRequirement(Requirements* out, const Memory* params) {
	std::lock_guard lock(g_mutex);
	if (!g_initialized) {
		return NOT_INITIALIZED;
	}
	if (out == nullptr || params == nullptr) {
		return ARGUMENT_NULL;
	}
	const uint64_t blocks = SharedBlocks(params->profile);
	if (blocks == 0) {
		return INVALID_PARAMETER;
	}
	*out = {BLOCK_SIZE, BLOCK_SIZE, blocks};
	return OK;
}

EXPORT GUEST int scePsmlMfsrCreateSharedResources(void** out, const SharedParameters* params) {
	std::lock_guard lock(g_mutex);
	if (!g_initialized) {
		return NOT_INITIALIZED;
	}
	if (out == nullptr || params == nullptr || params->memory.blocks == nullptr) {
		return ARGUMENT_NULL;
	}
	const uint64_t required = SharedBlocks(params->memory.profile);
	if (required == 0 || params->memory.flags != 0) {
		return INVALID_PARAMETER;
	}
	if (params->memory.block_count < required) {
		return INSUFFICIENT_BUFFER;
	}
	if (g_shared) {
		return TOO_MANY_SHARED_RESOURCES;
	}
	g_shared = std::make_unique<Shared>();
	*out     = g_shared.get();
	return OK;
}

EXPORT GUEST int scePsmlMfsrReleaseSharedResources(void* resources) {
	std::lock_guard lock(g_mutex);
	if (!g_initialized) {
		return NOT_INITIALIZED;
	}
	if (!g_shared || resources != g_shared.get()) {
		return INVALID_SHARED_RESOURCES;
	}
	if (g_shared->contexts != 0) {
		return INVALID_CONTEXT;
	}
	g_shared.reset();
	return OK;
}

EXPORT GUEST int scePsmlMfsrGetContextBufferRequirement1100(Requirements* out, const void* params) {
	std::lock_guard lock(g_mutex);
	if (!g_initialized) {
		return NOT_INITIALIZED;
	}
	if (out == nullptr || params == nullptr) {
		return ARGUMENT_NULL;
	}
	*out = {BLOCK_SIZE, BLOCK_SIZE, 1};
	return OK;
}

EXPORT GUEST int scePsmlMfsrCreateContext1100(void** out, const ContextParameters* params) {
	if (params == nullptr) {
		return ARGUMENT_NULL;
	}
	return CreateContext(out, &params->memory, params->width, params->height, params->shared, true);
}

EXPORT GUEST int scePsmlMfsrReleaseContext(void* context) {
	std::lock_guard lock(g_mutex);
	if (const int error = CheckContext(context); error != OK) {
		return error;
	}
	if (auto* shared = g_contexts.at(context)->shared; shared != nullptr) {
		shared->contexts--;
	}
	g_contexts.erase(context);
	return OK;
}

EXPORT GUEST int scePsmlMfsrGetDispatchMfsrPacketSizeInDwords(const void* context, uint32_t* out) {
	std::lock_guard lock(g_mutex);
	if (const int error = CheckContext(context); error != OK) {
		return error;
	}
	if (out == nullptr) {
		return ARGUMENT_NULL;
	}
	*out = PACKET_DWORDS;
	return OK;
}

EXPORT GUEST int scePsmlMfsrGetDispatchMfsrPacket1100(const void* context, const CommandSpace* space, const DispatchParameters* params) {
	return Dispatch(context, space, params);
}

// ------------------------------------------------------- the others: Saros does not call them, but the loader wants all names to be there

#define REFUSE(name, error)    \
	EXPORT GUEST int name() {  \
		return error;          \
	}
REFUSE(scePsmlMfsrGetContextBufferRequirement, NOT_INITIALIZED)
REFUSE(scePsmlMfsrGetContextBufferRequirement800M3, NOT_INITIALIZED)
REFUSE(scePsmlMfsrGetContextBufferRequirement800M3_2, NOT_INITIALIZED)
REFUSE(scePsmlMfsrGetContextBufferRequirementFrom2023July, NOT_INITIALIZED)
REFUSE(scePsmlMfsrCreateContext, NOT_INITIALIZED)
REFUSE(scePsmlMfsrCreateContext800M3, NOT_INITIALIZED)
REFUSE(scePsmlMfsrCreateContext800M3_2, NOT_INITIALIZED)
REFUSE(scePsmlMfsrCreateContext1300, NOT_INITIALIZED)
REFUSE(scePsmlMfsrCreateContextFrom2023July, NOT_INITIALIZED)
REFUSE(scePsmlMfsrGetDispatchMfsrPacket, NOT_INITIALIZED)
REFUSE(scePsmlMfsrGetDispatchMfsrPacket900, NOT_INITIALIZED)
REFUSE(scePsmlMfsrGetDispatchMfsrPacket1000, NOT_INITIALIZED)
REFUSE(scePsmlMfsrGetDispatchMfsrPacket1300, NOT_INITIALIZED)
REFUSE(scePsmlMfsrGetDispatchMfsrPacketFrom2023July, NOT_INITIALIZED)
REFUSE(scePsmlMfsrGetMipmapBias, NOT_INITIALIZED)
REFUSE(scePsmlMfsrSelectConfig, NOT_INITIALIZED)
REFUSE(scePsmlMfsrRequestCapture, NOT_INITIALIZED)
REFUSE(scePsmlMfsrIsCaptureInProgress, NOT_INITIALIZED)
REFUSE(scePsmlMfsrEnableSpecularAA, NOT_INITIALIZED)
REFUSE(scePsmlMfsrEnableQuality8K, NOT_INITIALIZED)
REFUSE(scePsmlMfsrEnableLightWeight, NOT_INITIALIZED)
REFUSE(scePsmlMfsr2Init, MFSR2_NOT_AVAILABLE)
REFUSE(scePsmlMfsr2GetSharedResourcesInitRequirement, MFSR2_NOT_INITIALIZED)
REFUSE(scePsmlMfsr2CreateSharedResources, MFSR2_NOT_INITIALIZED)
REFUSE(scePsmlMfsr2ReleaseSharedResources, MFSR2_NOT_INITIALIZED)
REFUSE(scePsmlMfsr2GetContextInitRequirement, MFSR2_NOT_INITIALIZED)
REFUSE(scePsmlMfsr2CreateContext, MFSR2_NOT_INITIALIZED)
REFUSE(scePsmlMfsr2ReleaseContext, MFSR2_NOT_INITIALIZED)
REFUSE(scePsmlMfsr2GetDispatchPacketsSizeInDwords, MFSR2_NOT_INITIALIZED)
REFUSE(scePsmlMfsr2GetDispatchPackets, MFSR2_NOT_INITIALIZED)
