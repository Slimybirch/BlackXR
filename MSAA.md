# MSAA: what it would take (2026-12-26, from reading the code; the PC part built the same day: NOTES, "MSAA (PCVR, Steam Frame)")

Verdict: possible. PCVR and Steam Frame: medium. Quest standalone: big, and only worth it after multiview.

## Now
- Every target and pipeline is one sample (native/vulkan.cpp: CreateImage, Pass, the pipelines). ANTI-ALIASING has OFF, FXAA (edges softened
  as the frame goes to the screen) and SSAA 2X (twice as wide and high: 4 times the pixels shaded).
- MSAA smooths the edges of models. Cut-outs (fences, leaves) need alpha to coverage as well; shimmer inside textures and shiny surfaces stays.

## Proof it fits this game
blackVR (MIT, 6e6f829) has it on the same renderer family: OFF/2x/4x/8x, default 4x. Its src/d3d/vulkan.cpp:
- Samples(): the count the GPU has for the colour and depth formats, stepped down until it fits.
- CreateTargetResource(): only targets of the guest's full size are multisampled; the glow and blur ones stay at one.
- Feedback() / Flat(): anything that reads the scene gets a one-sample copy (vkCmdResolveImage; depth by a pass), kept until the next write.
- alphatocoverage() in the pixel shaders, for alpha-tested draws that don't blend.
Our renderer has diverged a lot from theirs: the way carries over, the code doesn't paste in.
black-pc's note says MSAA doesn't fit the game, because its blur reads depth back: a Direct3D 9 limit, not a Vulkan one.

## The work, PCVR and Steam Frame (medium)
1. Sample count per image; part of the pipeline, pass and framebuffer keys.
2. The scene's colour and depth multisampled, in both paths (dynamic rendering, and render passes).
3. One-sample copies for every reader: the game's blur, glow and final colour pass, CopyRects, read-backs, the present, the scope, eyeshots.
4. The lighting pass: reads colour and depth copies already (Feedback); they become resolves. Depth resolved by one sample, not averaged,
   or shadows and AO halo at edges.
5. Our own draws into the scene at its count: gun, hands, arms, stocks, range (range_draw.inc), tags.
6. Alpha to coverage for fences and leaves.
7. The setting, changed live; dynamic resolution's remake of targets; the option in the menu and black.toml.
8. Tests: pictures off against on, every level's glow, scope, explosions, night lighting; gpu ms each way.

## Why the Quest is big
- A tiled GPU does MSAA cheaply only if the samples never leave the tile memory: one pass, resolved at its end. Here an eye's scene is begun
  several times (10.9 big renderings a frame for both eyes, NOTES 2026-12-23), each a load and a store. At 4x each moves four times as much:
  about 73 MB per load or store of colour and depth at 1476x1546 (before the GPU's compression), against 18 now.
- The budget: 13.9 ms a frame at 72 Hz; fights measured at 11.7-12.3 ms gpu. About 2 ms spare.
- So first: the scene kept to one or two passes an eye (what breaks it: the game's copies and the effects that read the scene), then multiview,
  then 2X with resolves at the pass's end, measured on the headset.

## The Quest, built 2026-12-26 (not on, not measured on a headset)
Multiview (dev_lean letter b), the resolve at the pass's end (e) and shaders without a needless discard (z): NOTES, "Both eyes in one pass". With b on, ANTI-ALIASING offers
MSAA 2X and 4X on the Quest too; without it the menu is as it was. The samples are still stored between the frame's 4 big renderings, as blackVR's are.
