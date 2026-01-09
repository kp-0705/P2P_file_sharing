#ifndef UTILS_H
#define UTILS_H

#include <string>

using namespace std;

// Utility functions
void set_log_filename(const string &filename);
void log_message(const string &msg, bool also_console = true);
string calculate_sha1(const char* data, size_t len);
string get_filename(const string& filepath);

#endif // UTILS_H