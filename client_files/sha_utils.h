#ifndef SHA_UTILS_H
#define SHA_UTILS_H

#include "local_file_info.h"
#include <string>

using namespace std;

// Constants
extern const int CHUNK_SIZE;

// SHA1 calculation functions
bool calculate_sha1(LocalFileInfo &file_info, int chunk_num, const string& filepath);

#endif // SHA_UTILS_H