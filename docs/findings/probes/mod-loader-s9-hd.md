# Mod loader S9: wide backgrounds + HD textures — the engine facts used (2026-12-07)

Evidence: IDA pseudocode of `0x47ca05` / `0x47193c`, live runs under the mod loader (wine 1920×1080 / 2520×1080;
the Steam exe on cutestation's RTX 5060 through rhost), `rml det` on/off IDENTICAL for both features.

- **UI pictures at N× texels keep retail's layout** when the slot keeps the original size: `0x47193c`'s UVs are
  texel coordinates divided by `slot[1]` / `slot[2]`, so a texture created at N× the size retail asks D3DX for
  (`0x4cd30e`), with the slot's w / h set back afterwards, draws the same rectangles from N× the texels. [probe:
  1080p shop HUD and title with a ×2 pack, layouts unchanged; det IDENTICAL]
- **Full-screen pictures**: `bmp/ivent/bg_*.bmp` = a 640×480 picture at the top-left of a 1024×512 texture, drawn as
  one RHW quad covering the 4:3 view; `bmp/title_bg2.bmp` = 640×840 in a 1024² texture, a 480-row window scrolled down
  (v range moves); `bmp/worldmap_*.bmp`, `bmp/boukenguild_bg.bmp` the same 640×480 layout. Outpainted side strips
  drawn as extra quads beside them (same vertices: fade colour kept) need no engine change. [probe]
- **Glyph text** (`0x47ca05`): each glyph is its own small texture (`0x73dde44[slot]`, built by `0x47cf22` through
  D3DX); the quad's source rect is the constant [1, 1, 41, 41] over the fixed descriptor `0x73b18b8`, destination
  height `42 · scale · 0.65 · 0.76` virtual px (scale = arg 5; width = the glyph's advance × the same factor), min/mag
  filter linear (TSS 16 / 17 = 2). So at 1080p (×2.25) a scale-1 glyph is drawn at ~1.1× its atlas size, ~1.5× at
  1440p, ~2.2× at 4K; a ×2 glyph texture would map correctly (normalised UVs). [doc + probe: "Button 4: Change Camera"
  is ~380 px wide at 1080p from a 672-px atlas line]
- `byte_438b784 & 1` switches `0x47ca05` to another text path (`0x4054c0`) — not looked at. [doc]
