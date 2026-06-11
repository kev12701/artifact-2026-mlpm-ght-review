#ifndef OUTPUT_H
#define OUTPUT_H

#include "gdstk/gdstk.hpp"
#include "polygon.h"
#include "utils.h"
#include <vector>

uint32_t LoadConfig(char *argv[]);
void WriteGDS(DataLoader& dataLoader, std::vector<Point>& results);

#endif
