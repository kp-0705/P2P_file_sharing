#include "sha_utils.h"
#include "utils.h"
#include <fcntl.h>
#include <unistd.h>
#include <iostream>

using namespace std;

const int CHUNK_SIZE=512*1024; // Define CHUNK_SIZE here

bool calculate_sha1(LocalFileInfo& file_info,int chunk_num,const string& filepath){
    int fd=open(filepath.c_str(),O_RDONLY);
    if(fd<0){
        perror("open");
        return false;
    }
    off_t offset=(chunk_num-1)*CHUNK_SIZE;
    if(lseek(fd,offset,SEEK_SET)<0){
        perror("lseek");
        close(fd);
        return false;
    }
    char buffer[CHUNK_SIZE];
    ssize_t bytes_read=read(fd,buffer,CHUNK_SIZE);
    if(bytes_read<0){
        perror("read");
        close(fd);
        return false;
    }
    string hash=calculate_sha1(buffer,bytes_read);
    file_info.chunk_hashes[chunk_num]=hash;
    close(fd);
    return true;
}