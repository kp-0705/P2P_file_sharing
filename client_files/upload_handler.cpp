#include "upload_handler.h"
#include "utils.h"
#include "sha_utils.h"
#include "local_file_info.h"
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <iostream>
#include <sstream>
#include <sys/socket.h>
#include <mutex>

using namespace std;

// External variables (defined in client.cpp)
extern mutex client_files_mutex;
extern map<string, LocalFileInfo> client_shared_files;

void handle_upload_command(int sock,const string& line,string userid){
    string cmdd,group_id,filepath;
    istringstream iss(line);
    if(!(iss>>cmdd>>group_id>>filepath)){
        cout<<"Invalid upload command format"<<endl;
        return;
    }

    int local_fd=open(filepath.c_str(),O_RDONLY);
    if(local_fd<0){
        perror("open");
        cout<<"Error: Cannot open local file '"<<filepath<<"'."<<endl;
        return;
    }

    LocalFileInfo file_info;
    file_info.filename=get_filename(filepath);
    struct stat st;
    fstat(local_fd,&st);
    file_info.file_size=st.st_size;
    file_info.total_chunks=(file_info.file_size==0)?1:(file_info.file_size+CHUNK_SIZE-1)/CHUNK_SIZE;

    log_message("Hashing file... ("+to_string(file_info.total_chunks)+" chunks)",false);
    bool hashing_ok=true;
    for(int i=1;i<=file_info.total_chunks;++i){
        if(!calculate_sha1(file_info,i,filepath)){
            hashing_ok=false;
            break;
        }
    }
    close(local_fd);

    if(!hashing_ok){
        log_message("Hashing failed, aborting upload.",false);
        return;
    }

    stringstream concatenated_hashes;
    for(int i=1;i<=file_info.total_chunks;++i)concatenated_hashes<<file_info.chunk_hashes[i];
    string root_hash=concatenated_hashes.str();

    { // protect shared map update
        lock_guard<mutex> lock(client_files_mutex);
        client_shared_files[file_info.filename]=file_info;
    }

    log_message("Announcing '"+filepath+"' in "+to_string(file_info.total_chunks)+" chunk(s)...",false);
    for(int i=1;i<=file_info.total_chunks;++i){
        string chunk_cmd;
        if(i==1){
            chunk_cmd="upload_file "+group_id+" "+filepath+" "+to_string(i)+" "+userid+" "+root_hash+"\n";
        }else{
            chunk_cmd="upload_file "+group_id+" "+filepath+" "+to_string(i)+" "+userid+"\n";
        }
        send(sock,chunk_cmd.c_str(),chunk_cmd.size(),0);

        string response;
        char c;
        while(recv(sock,&c,1,0)>0){
            if(c=='\n')break;
            response.push_back(c);
        }

        log_message("  - Chunk "+to_string(i)+": "+response,false);
    }
    log_message("Finished announcing all chunks."+to_string(file_info.total_chunks)+" chunk(s) announced.");
}