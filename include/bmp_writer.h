#ifndef BMP_WRITER_H
#define BMP_WRITER_H

#include "cli.h"
#include "image.h"

AppStatus bmpWriteRgbImage(const char *path, const RgbImage *img);

#endif