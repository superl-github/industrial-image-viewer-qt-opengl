// stb_image 的实现放在 Render 组：CalcRgb.cpp 的 JPG2RGB 需要它。
// 不能留在 Parse/ImageParse.cpp，否则关闭 MediaIO（不要 FFmpeg）后，
// 静态链接会因为缺少 stbi_* 符号而失败。
#define STBI_WINDOWS_UTF8
#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"
