#ifndef LOCAL_FILE_INFO_H
#define LOCAL_FILE_INFO_H

#include <string>
#include <map>

using namespace std;

// Local File Information Structure
struct LocalFileInfo {
    string filename;
    long long file_size;
    int total_chunks;
    map<int, string> chunk_hashes; // Stores SHA-1 hash for each chunk
};

#endif // LOCAL_FILE_INFO_H