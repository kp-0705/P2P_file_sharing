#ifndef DOWNLOAD_MODULE_H
#define DOWNLOAD_MODULE_H

#include <string>
#include <vector>
#include <set>
#include <map>
#include <iostream>
#include <sstream>
#include <algorithm>
#include <sys/socket.h>
#include <unistd.h>
#include <fcntl.h>
#include "local_file_info.h"
#include "utils.h"
#include "network.h"

using namespace std;

// External dependencies
extern const int CHUNK_SIZE;
extern map<string, LocalFileInfo> client_shared_files;
extern int sock;

// Download module functions
string download_chunk_from_peer(const string& ip,int port,string& filepath,const string& dest_path,int chunk_num,int total_chunks);
void calldownload(const string& cmd_line,const string& tracker_response,string user_id);
string fullfilesha(string& filepath,int total_chunks);

// Helper functions that download module needs (declared in client.cpp)
extern int connectToPeer(const string &ip, int port);
extern void log_message(const string &msg, bool also_console);
extern string get_filename(const string& filepath);
extern string calculate_sha1(const char* data, size_t len);

#endif // DOWNLOAD_MODULE_H