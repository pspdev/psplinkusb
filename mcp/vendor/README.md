# Bundled C libraries

The optional host tool builds offline. These upstream files are unmodified. Keep the notices when redistributing. Verify SHA-256 from this directory after updating the pinned revisions.

- [yyjson 0.13.0](https://github.com/ibireme/yyjson/tree/6447536015f3d600f3d65323b10976103b337ca7) uses the MIT license. The two sources come from src/. See yyjson/LICENSE.
- [LodePNG](https://github.com/lvandeve/lodepng/tree/e0ef5da96da641549292b5087f085d358c62f3bf) includes its license in both files. The file lodepng.cpp is saved as lodepng.c to select its C implementation.

```text
45e384d3d52c73cba3a64d6e6c25d47cd738cd8a55c30629e3201046eda62947  yyjson/LICENSE
d2d58ef0a3b2267862dc363832c4f3185fd375aea933d5d3419d1a940d6ece2e  yyjson/yyjson.c
ef803cda5c06b8962face6dfa39c3284b3bcf3e73f4d7317664690cc779679ca  yyjson/yyjson.h
f13d61a236601676f93c469ab31519faa30696c17e6abb267ebd945deac82c12  lodepng/lodepng.c
0af6855efe5ae33fabc342c1a5dc7866c39be5e23b69518c9a2cc9155db0808a  lodepng/lodepng.h
```

## LodePNG license

Copyright (c) 2005-2026 Lode Vandevenne

This software is provided 'as-is', without any express or implied
warranty. In no event will the authors be held liable for any damages
arising from the use of this software.

Permission is granted to anyone to use this software for any purpose,
including commercial applications, and to alter it and redistribute it
freely, subject to the following restrictions:

    1. The origin of this software must not be misrepresented; you must not
    claim that you wrote the original software. If you use this software
    in a product, an acknowledgment in the product documentation would be
    appreciated but is not required.

    2. Altered source versions must be plainly marked as such, and must not be
    misrepresented as being the original software.

    3. This notice may not be removed or altered from any source
    distribution.
