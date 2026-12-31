# The longer list

3,782 shaders and 1,430 graphics pipelines of version 01.000.000. The launcher uses it when the renderer can [build it before the game starts](../../../experiments/prepare-shaders/README.md).

Most of it comes from the list that the players of [yumlevi/KytyPS5](https://github.com/yumlevi/KytyPS5) (GPL-2.0) recorded, converted for the kit's renderer. The rest is the kit's own list and what our own runs added. 794 entries of the other port were in a form that this renderer never asks for. They were removed on December 28. On December 31 a further 263 shaders and 236 pipelines were added from play in Shattered Rise and up to the first boss. 136 shaders and 44 pipelines are [predictions](../../../experiments/prepare-shaders/README.md#predicted-entries): no game has asked for them yet. The `.use` file holds the order in which the game needs the shaders.

Both files hold hashes and draw settings, no code from the game.
