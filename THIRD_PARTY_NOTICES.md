# Third-Party Notices

The IE Recomp DS engine itself is licensed under the [MIT License](LICENSE) (Copyright (c) 2026 NassCT, starting from
matheus2x's MIT-licensed port). Below is a summary of all third-party code, shaders, tools, and fonts bundled in this
repository or staged into the published kits (`licenses/`).

## Runtime Libraries, Shaders, and Tools

| Component | Version / Source | License | Location / Kit Staging |
|---|---|---|---|
| **SDL3** | `3.4.18` ([libsdl.org](https://libsdl.org)) | zlib License | Linked / bundled in kits (`licenses/SDL3.txt`) |
| **Dear ImGui** | `v1.92.9b` ([ocornut/imgui](https://github.com/ocornut/imgui)) | MIT License | Fetched at build time and staged in PC kits (`sdk/imgui/`, `licenses/imgui.txt`) |
| **AMD FidelityFX Super Resolution 1 (FSR 1)** | `ffx_fsr1.h` ([GPUOpen-Effects/FidelityFX-FSR](https://github.com/GPUOpen-Effects/FidelityFX-FSR)), Copyright (c) 2021 Advanced Micro Devices, Inc. | MIT License | [`runtime/shaders/easu.frag.hlsl`](runtime/shaders/easu.frag.hlsl), [`runtime/shaders/rcas.frag.hlsl`](runtime/shaders/rcas.frag.hlsl), [`runtime/shaders/LICENSE-fidelityfx-fsr.txt`](runtime/shaders/LICENSE-fidelityfx-fsr.txt) (`licenses/fidelityfx-fsr.txt`) |
| **SMAA (Enhanced Subpixel Morphological Antialiasing)** | [iryoku/smaa](https://www.iryoku.com/smaa/), Copyright (C) 2013 Jorge Jimenez, Jose I. Echevarria, Belen Masia, Fernando Navarro, Diego Gutierrez | MIT License | [`runtime/shaders/smaa/SMAA.hlsl`](runtime/shaders/smaa/SMAA.hlsl), `AreaTex.h`, `SearchTex.h`, [`runtime/shaders/LICENSE-smaa.txt`](runtime/shaders/LICENSE-smaa.txt) (`licenses/smaa.txt`) |
| **FXAA** | Clean-room HLSL implementation following Timothy Lottes' FXAA 3.11 algorithm (NVIDIA) | MIT License (engine) | [`runtime/shaders/fxaa.frag.hlsl`](runtime/shaders/fxaa.frag.hlsl) |
| **ds-decomp (`dsd`)** | `v0.12.1` ([AetiasHax/ds-decomp](https://github.com/AetiasHax/ds-decomp); DS Protect decryption credit to taxicat1) | MIT License | Function maps (`config/*/dsd/`) and pinned SHA-256 binary in PC kits (`bin/dsd`, `licenses/dsd.txt`) |

> **Note on Windows compiler toolchain:** `toolchain.txt` inside the Windows kit references a pinned `llvm-mingw`
> archive ([mstorsjo/llvm-mingw](https://github.com/mstorsjo/llvm-mingw), Apache-2.0 with LLVM Exception / ISC / MIT)
> downloaded directly onto the player's PC by the launcher; it is not committed to this repository.

## Fonts (5 SIL Open Font License 1.1 Families)

All bundled fonts are licensed under the **SIL Open Font License, Version 1.1 (OFL-1.1)**. Their full licence texts sit
next to the font files and are copied into kits where applicable.

| Font Family | Copyright | Use | Location / Licence File |
|---|---|---|---|
| **Barlow Semi Condensed** (`Medium`, `Bold`) | Copyright 2017 The Barlow Project Authors ([jpt/barlow](https://github.com/jpt/barlow)) | Pause menu body and labels (`fonts_embedded.h`) | [`runtime/ui/fonts/OFL-BarlowSemiCondensed.txt`](runtime/ui/fonts/OFL-BarlowSemiCondensed.txt) (`licenses/barlow-semi-condensed.txt`) |
| **Kanit** (`SemiBoldItalic`, `BlackItalic`) | Copyright 2020 The Kanit Project Authors ([cadsondemak/kanit](https://github.com/cadsondemak/kanit)) | Pause menu headings (`fonts_embedded.h`) | [`runtime/ui/fonts/OFL-Kanit.txt`](runtime/ui/fonts/OFL-Kanit.txt) (`licenses/kanit.txt`) |
| **Noto Sans JP** (`Subset`) | Copyright 2014-2021 Adobe (with Reserved Font Name 'Source') | Japanese pause menu & achievement glyphs (`fonts_embedded.h`) | [`runtime/ui/fonts/OFL-NotoSansJP.txt`](runtime/ui/fonts/OFL-NotoSansJP.txt) (`licenses/noto-sans-jp.txt`) |
| **Atkinson Hyperlegible** (`Regular`) | Copyright 2020 Braille Institute of America, Inc. | Optional HD text font in `TexteHD` / `TexteHD-en` / `TexteHD-it` / `TexteHD-es` | [`config/ie2fr/mods/TexteHD/hd/OFL-atkinson-hyperlegible.txt`](config/ie2fr/mods/TexteHD/hd/OFL-atkinson-hyperlegible.txt) |
| **Rubik** (`Regular`) | Copyright 2015 The Rubik Project Authors ([googlefonts/rubik](https://github.com/googlefonts/rubik)) | Optional HD text font in `TexteHD` / `TexteHD-en` / `TexteHD-it` / `TexteHD-es` | [`config/ie2fr/mods/TexteHD/hd/OFL-rubik.txt`](config/ie2fr/mods/TexteHD/hd/OFL-rubik.txt) |
