#include "download_module.h"
#include "local_file_info.h"
#include "utils.h"
#include "sha_utils.h"
#include <iomanip>
#include <sys/stat.h> 
// this function verifies file integrity after download completion
string fullfilesha(string& filepath,int total_chunks){
    stringstream fullhash;    
    for(int i=1;i<=total_chunks;++i){
        // read chunk from file and calculate its SHA
        int fd=open(filepath.c_str(),O_RDONLY);
        if(fd<0){
            log_message("Error: cannot open downloaded file for SHA calculation",true);
            return "";
        }
        off_t offset=(i-1)*CHUNK_SIZE;
        if(lseek(fd,offset,SEEK_SET)<0){
            log_message("Error: cannot seek in downloaded file",true);
            close(fd);
            return "";
        }        
        char buffer[CHUNK_SIZE];
        ssize_t bytes_read=read(fd,buffer,CHUNK_SIZE);
        close(fd);        
        if(bytes_read<0){
            log_message("Error: Cannot read chunk from downloaded file",true);
            return "";
        }        
        // calculate sha for this chunk and append to full hash
        string chunk_hash=calculate_sha1(buffer,bytes_read);
        fullhash<<chunk_hash;
    }    
    return fullhash.str();
}

// download a specific chunk from a peer server
string download_chunk_from_peer(const string& ip,int port,string& filepath,const string& dest_path,int chunk_num,int total_chunks){
    int sock=connectToPeer(ip,port);
    if(sock<0){
        cerr<<"Failed to connect to peer for chunk "<<chunk_num<<endl;
        return "";
    }
    // Send request to peer
    string request_msg=filepath+" "+to_string(chunk_num)+"\n";
    send(sock,request_msg.c_str(),request_msg.size(),0);
    int fd=open(dest_path.c_str(),O_WRONLY|O_CREAT,0666);
    if(fd<0){
        log_message("ERROR: Cannot create/open file: "+dest_path,true);
        close(sock);
        return "";  
    }

    // calculate file position for this chunk
    off_t offset=(chunk_num-1)*CHUNK_SIZE;
    if(lseek(fd,offset,SEEK_SET)<0){
        perror("lseek");
        close(sock);
        close(fd);
        return "";
    }

    log_message("  -> Downloading chunk "+to_string(chunk_num)+" from "+ip+":"+to_string(port),false);
    
    // Step 1: Read SHA hash from peer (terminated by newline)
    string received_hash;
    char ch;
    while(true){
        ssize_t r=recv(sock,&ch,1,0);
        if(r<=0){
            cerr<<"Failed to read hash delimiter or connection closed\n";
            close(sock);
            close(fd);
            return "";
        }
        if(ch=='\n'){
            break;
        }
        received_hash.push_back(ch);
    }
    // validate that peer sent hash and not an error message
    if(received_hash.find("ERROR")!=string::npos){
        cerr<<"Peer error for chunk "<<chunk_num<<": "<<received_hash<<endl;
        close(sock);
        close(fd);
        return "";
    }
    
    // Step 2: Receive actual chunk data from peer
    vector<char> buf;
    buf.reserve(CHUNK_SIZE);
    ssize_t total_received=0;
    while(total_received<CHUNK_SIZE){
        ssize_t to_read=CHUNK_SIZE-total_received;
        char tmp[4096];
        int bytes_to_read=(to_read<(ssize_t)sizeof(tmp))?to_read:(ssize_t)sizeof(tmp);            
        ssize_t r=recv(sock,tmp,bytes_to_read,0);
        if(r<0){
            perror("recv");
            close(sock);
            close(fd);
            return "";
        }
        if(r==0)break; // peer closed
        buf.insert(buf.end(),tmp,tmp+r);
        total_received+=r;
        // Break when we receive full chunk or when connection closes
    }

    // Step 3: Verify chunk integrity by comparing SHA hashes
    string calculated_hash=calculate_sha1(buf.data(),total_received);
    
    if(received_hash!=calculated_hash){
        cerr<<"SHA mismatch for chunk "<<chunk_num<<" (received vs calculated)\n";
        cout<<"Received hash: "<<received_hash<<endl;
        cout<<"Calculated hash: "<<calculated_hash<<endl;
        cout<<endl;
        close(sock);
        close(fd);
        return ""; // Don't write corrupted data
    }

    // Step 4: Write verified chunk to destination file
    ssize_t written=0;
    const char* write_ptr=buf.data();
    ssize_t to_write=total_received;
    while(to_write>0){
        ssize_t w=write(fd,write_ptr+written,to_write);
        if(w<=0){
            perror("write");
            break;
        }
        written+=w;
        to_write-=w;
    }
    close(fd);
    close(sock);
    return calculated_hash;
}

// Main download function using rarest-first algorithm
// Downloads file chunks from multiple peers prioritizing rarest chunks first
void calldownload(const string& cmd_line,const string& tracker_response,string user_id){
    log_message("Starting download process...",true);
    try{
        // Check if tracker response indicates an error first
        if(tracker_response.find("ERROR")!=string::npos||tracker_response.empty()||tracker_response=="$"){
            log_message("Download failed: Invalid tracker response or error - "+tracker_response,true);
            return;
        }
        
        // Step 1: Parse tracker response to get available peers and chunks
        struct PeerInfo {
            string ip;
            int port;
            set<int> chunks;
        };
    vector<PeerInfo> available_peers;
    map<int,int> chunk_rarity;
    int total_chunks=0;
    
    //  download command to extract parameters
    string command,groupid,finame,dest_path;
    istringstream(cmd_line)>>command>>groupid>>finame>>dest_path;
    string filename=finame;
    size_t pos=finame.find_last_of('/');
    if (pos!=string::npos) {
        filename=finame.substr(pos+1);
    }
    
    // make complete local file path
    string local_filepath=dest_path;
    if(!dest_path.empty()&&dest_path.back()!='/'){
        local_filepath+="/";
    }
    local_filepath+=filename;

    // if destination directory exists or not
    if(!dest_path.empty()){
        struct stat st;
        if(stat(dest_path.c_str(),&st)!=0||!S_ISDIR(st.st_mode)){
            log_message("ERROR: Destination directory does not exist: "+dest_path,true);
            return;
        }
    }

    istringstream ss(tracker_response);
    string token;
    string filepath;
    cout<<endl;
    while(getline(ss,token,'%')){
        if(token.empty())continue; // Skip empty tokens
        
        PeerInfo peer;
        peer.ip=token;
        // log_message("Parsing peer: "+peer.ip,false);
        if(!getline(ss,token,'%'))break;
        if(token.empty())continue;
        if(token.empty()||!isdigit(token[0]))continue; // Skip invalid port
        peer.port=stoi(token);
        // log_message("  Peer port: "+to_string(peer.port),false);
        if(!getline(ss,token,'%'))break;
        filepath=token;
        // log_message("  Filepath on peer: "+filepath,false);
        if(!getline(ss,token,'%'))break; // Skip one field
        if(!getline(ss,token,'%'))break; // Get chunk list
        
        // Parse chunk numbers for this peer
        if(!token.empty()){
            stringstream chunk_ss(token);
            string chunk_num_str;
            while(getline(chunk_ss,chunk_num_str,',')){
                if(!chunk_num_str.empty()&&isdigit(chunk_num_str[0])){
                    // cout<<endl;
                    int chunk_num=stoi(chunk_num_str);
                    // cout<<" "<<chunk_num;
                    peer.chunks.insert(chunk_num);
                    chunk_rarity[chunk_num]++;
                    if(chunk_num>total_chunks)total_chunks=chunk_num;
                }
            }
        }
        // cout<<endl;

        // only add peers that actually have chunks
        if(!peer.chunks.empty()){
            available_peers.push_back(peer);
        }
    }    
    log_message("Found "+to_string(available_peers.size())+" peers for a file with "+to_string(total_chunks)+" total chunks.",false);
    
    // check if we found any valid data
    if(available_peers.empty()||total_chunks==0){
        log_message("Error: No peers found or file has no chunks. Cannot download.",false);
        return;
    }
    
    // step 2: create simple sequential queue and assign chunks to peers in round-robin fashion
    log_message("Creating sequential chunk queue and using round-robin peer assignment.",false);
    int completed_chunks=0;

    // index into available_peers to rotate assignments across peers
    size_t peer_index=0;
    size_t peer_count=available_peers.size();

    // STEP 3: Execute the Downloads - iterate chunks in order and try peers in round-robin order
    for(int chunk_to_download=1;chunk_to_download<=total_chunks;++chunk_to_download){
        bool success=false;
        if(peer_count==0){
            cerr<<"No available peers to download from."<<endl;
            break;
        }

        // Try up to peer_count peers starting from peer_index (round-robin)
        for(size_t attempt=0;attempt<peer_count;++attempt){
            size_t idx=(peer_index+attempt)%peer_count;
            const auto &peer=available_peers[idx];

            if(!peer.chunks.count(chunk_to_download)){
                // this peer doesn't have the chunk; continue to next in round-robin
                continue;
            }

            // try this peer
            string calculated_sha=download_chunk_from_peer(peer.ip,peer.port,filepath,local_filepath,chunk_to_download,total_chunks);
            if(!calculated_sha.empty()){
                string fname=get_filename(local_filepath);
                client_shared_files[fname].chunk_hashes[chunk_to_download]=calculated_sha;
                completed_chunks++;

                // Show progress
                float progress=(completed_chunks*100.0f)/total_chunks;
                cout<<"\r[Progress] "<<completed_chunks<<"/"<<total_chunks
                    <<" ("<<fixed<<setprecision(1)<<progress<<"%) ";
                cout.flush();

                success=true;

                // advance peer_index so next chunk starts from the next peer (round-robin)
                peer_index=(idx+1)%peer_count;
                break; // chunk downloaded, move to next chunk
            } else {
                // failed from this peer, try next peer in rotation
                // do not advance peer_index permanently here; only advance after a successful download
            }
        }

        if(!success){
            cerr<<"Failed to download chunk "<<chunk_to_download<<" from any peer."<<endl;
            // keep peer_index unchanged so next chunk will try the same rotation start
        }else{
            // Notify tracker that we now have this chunk
            string chunk_cmd="upload_file "+groupid+" "+filepath+" "+to_string(chunk_to_download)+" "+user_id+"\n";
            send(sock,chunk_cmd.c_str(),chunk_cmd.size(),0);
            string resp;
            char ch;
            while(recv(sock,&ch,1,0)>0){
                if(ch=='\n')break;
                resp.push_back(ch);
            }
        }
    }
    
    // Final progress display and completion check
    cout<<"\nProgress Download finished: "<<completed_chunks<<"/"<<total_chunks 
         <<" chunks downloaded successfully"<<endl;
    
    // Only proceed with SHA verification if ALL chunks were downloaded
    if(completed_chunks==total_chunks){
        log_message("all chunks downloaded successfully. starting file verification",false);
        log_message("requesting sha from tracker for verification",false);
        
        // request file SHA from tracker for integrity verification
        string getSHA_cmd="getSHA "+groupid+" "+filepath+" "+user_id+"\n";
        send(sock,getSHA_cmd.c_str(),getSHA_cmd.size(),0);
        
        // read tracker's response containing file SHA
        string tracker_sha_response;
        char c;
        while(recv(sock,&c,1,0)>0){
            if(c=='\n')break;
            tracker_sha_response.push_back(c);
        }
        
        // log_message("Tracker SHA response: "+tracker_sha_response,false);
        
        // verify file integrity by comparing SHA hashes
        if(tracker_sha_response.find("ERROR")==string::npos&&!tracker_sha_response.empty()){
            // Calculate SHA from our downloaded file
            string calculated_sha=fullfilesha(local_filepath,total_chunks);
            
            if(calculated_sha==tracker_sha_response){
                log_message("success.",false);
            }else{
                log_message("warning SHA mismatch.",false);
                log_message("tracker SHA: "+tracker_sha_response,false);
                log_message("calculated SHA: "+calculated_sha,false);
            }
        }else{
            log_message("wrong: "+tracker_sha_response,false);
        }
        
        log_message("download completed successfully for: "+local_filepath,true);
    }else{
        // Handle incomplete download scenario
        int failed_chunks=total_chunks-completed_chunks;
        log_message("ERROR: download incomplete! "+to_string(failed_chunks)+" chunks failed to download.",false);
        log_message("file may be corrupted or incomplete: "+local_filepath,false);
    }
    
    }catch(const exception& e){
        log_message("ERROR: download failed - "+string(e.what()),false);
    }catch(...){
        log_message("ERROR: download failed - Unknown error occurred",false);
    }
}