#include "utils.h"
#include <iostream>
#include <openssl/sha.h>
#include <sstream>
#include <iomanip>
#include <fcntl.h>
#include <unistd.h>
#include <cstring>

using namespace std;

static bool first_log = true;
static string current_log_filename = "client.log";

void set_log_filename(const string& filename){
    current_log_filename=filename;
    first_log=true; // Reset for new file
}

void log_message(const string& msg,bool also_console){
    // Open with truncate on first call, append afterwards
    int flags=O_WRONLY|O_CREAT;
    if(first_log){
        flags|=O_TRUNC;
        first_log=false;
    }else{
        flags|=O_APPEND;
    }
    int fd=open(current_log_filename.c_str(),flags,0666);
    if(fd>=0){
        string log_entry=msg+"\n";
        write(fd,log_entry.c_str(),log_entry.size());
        close(fd);
    }
    if(also_console)cout<<msg<<endl;
}

string calculate_sha1(const char* data,size_t len){
    unsigned char hash[SHA_DIGEST_LENGTH];
    SHA1((unsigned char*)data,len,hash);
    stringstream ss;
    for(int i=0;i<SHA_DIGEST_LENGTH;++i)ss<<hex<<setw(2)<<setfill('0')<<(int)hash[i];
    return ss.str();
}

string get_filename(const string& filepath){
    size_t pos=filepath.find_last_of("/\\");
    return (pos!=string::npos)?filepath.substr(pos+1):filepath;
}