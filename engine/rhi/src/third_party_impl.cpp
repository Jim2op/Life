// Implementation units for header-only third-party libraries, compiled with their warnings off.
#if defined(_MSC_VER)
#pragma warning(push, 0)
#pragma warning(disable : 4189 4127 4324 4505 4100 4996 4244 4267)
#endif

#define VMA_IMPLEMENTATION
#include "vma.h"

#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STBI_WRITE_NO_STDIO
#include <stb_image_write.h>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_STDIO
#define STBI_ONLY_PNG
#include <stb_image.h>

#if defined(_MSC_VER)
#pragma warning(pop)
#endif
