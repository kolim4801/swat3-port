# Format Specification — `.res` and `.zip` Archives (FMT-1)

## Overview
All container archives in SWAT 3: Tactical Game of the Year Edition (`Swatdata.res`, `Scenes.res`, `Sound.res`, expansion missions `Missions/*.zip`, and user modifications `Mods/*.zip`) are standard PKZIP archives using 32-bit Central Directory records.

## Layout & Compression Methods
- **End of Central Directory (EOCD):** Magic `0x06054b50` (`"PK\x05\x06"`), 22 bytes minimum, located within the final 65 KiB of the archive; stores 16-bit entry count, 32-bit Central Directory byte size, and 32-bit Central Directory file offset (little-endian).
- **Central Directory File Header:** Magic `0x02014b50` (`"PK\x01\x02"`), 46 bytes fixed plus `name_len + extra_len + comment_len`. Key fields: compression method (`+10`, `u16`), CRC-32 (`+16`, `u32`), compressed size (`+20`, `u32`), uncompressed size (`+24`, `u32`), filename length (`+28`, `u16`), local header offset (`+42`, `u32`).
- **Local File Header:** Magic `0x04034b50` (`"PK\x03\x04"`), 30 bytes fixed plus local `name_len + extra_len`; payload begins immediately after.
- **Compression Methods Observed:**
  - `0` (`STORE`): uncompressed byte range (`Swatdata.res`, `Sound.res` entries).
  - `8` (`DEFLATE`): raw RFC 1951 Deflate stream without zlib header (`Scenes.res`, `Missions/*.zip`, selected `Swatdata.res` entries).

## VFS Layering Order (Highest to Lowest Priority)
1. Loose files under `$GAMEDATA/` (case-insensitive path match, `/` and `\` normalized).
2. Active user mod archives in `Mods/*.zip` (when enabled).
3. Active mission archive `Missions/<Mission>.zip` (for GOTY/Elite standalone mission packs).
4. Core archives `Scenes.res`, `Swatdata.res`, and `Sound.res`.
