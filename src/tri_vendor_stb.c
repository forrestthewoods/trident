/* tri_vendor_stb.c -- compiles the vendored stb_image (public domain / MIT,
   see THIRD_PARTY_NOTICES.md). Built without trident's warning flags. */
#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_PSD
#define STBI_NO_PIC
#define STBI_NO_PNM
#define STBI_NO_STDIO
#include "../third_party/stb/stb_image.h"

/* stb_truetype (public domain / MIT): the overlay UI font (src/tri_ui.c) */
#define STB_TRUETYPE_IMPLEMENTATION
#include "../third_party/stb/stb_truetype.h"
