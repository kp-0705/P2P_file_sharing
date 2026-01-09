Peer-to-Peer File Sharing System
=================================

This repository implements a simple chunked P2P file sharing system with two main components:

- `tracker` (in `tracker_files/`): central tracker server that manages users, groups, shared file metadata and logging.
- `client` (in `client_files/`): client that can register/login, create/join groups, upload and download files (chunked, rarest-first), and serve file chunks to peers.

This README describes: what each program implements, the major implementation details, which system calls are used (and why), how to build and run the programs, and a short list of limitations and next steps.

Overview of implementation
--------------------------

Tracker (`tracker_files/tracker.cpp`)
- Responsibilities:
  - Manage user accounts and logged-in sessions
  - Manage groups and membership requests
  - Track files shared by users: for each shared file it stores `FileRecord` with fields like `userid`, `userip`, `userport`, `filename`, `path`, `chunks` (set of chunk indices) and `root_hash` (full-file SHA stored on the tracker)
  - Respond to client commands: `REGISTER`, `create_user`, `login`, `logout`, `create_group`, `join_group`, `accept_request`, `list_requests`, `list_groups`, `upload_file` (register chunk), `getSHA` (return stored full-file SHA), `list_files`, `download_file` (returns peer list + chunk lists), `stop_share`
  - Simple file-based logging (no iostream/fstream) using POSIX `open`, `write`, `close` with a mutex to serialize log writes.
  - Optional forwarding to a second tracker (sync) via a forward socket if configured.

- Key structures:
  - `FileRecord` — metadata about each shared file and its available chunks
  - `Group` — owner, members, pending requests, and `vector<FileRecord>` of shared files
  - `registerr` — mapping from session key -> `REGISTER_user` (ip/port/user)
  - `logged_in_users` set guarded by `login_mtx`

Client (`client_files/client.cpp`)
- Responsibilities:
  - Connect to an active tracker (supports two trackers with automatic failover)
  - Allow a user to create accounts, login/logout, manage groups, upload and download files
  - Split files into fixed-size chunks (CHUNK_SIZE, default 512 KiB) and compute per-chunk SHA1s (using OpenSSL) and a concatenated root SHA used by the tracker for final integrity checks
  - Upload: compute chunk hashes and announce each chunk to the tracker with `upload_file` commands (first chunk includes `root_hash`)
  - Download: request peer+chunk information from tracker (`download_file`), choose rarest-first order, download chunks from peers (connect to peer, receive chunk SHA then chunk data), validate chunk SHA, write chunk to local file, notify tracker of new chunks via `upload_file` so others can fetch them
  - After all chunks downloaded, request `getSHA` from tracker and compare the calculated concatenated SHA with the tracker's stored `root_hash`.
  - Acts as a peer server (listener thread) to serve chunk requests to other clients.

- Major modules:
  - `download_module.cpp/h` — parsing tracker's peer list, rarest-first queue, chunk download & verification, tracker notification
  - `sha_utils.cpp/h` — chunk hashing and full-file SHA computation
  - `upload_handler.cpp` — hashing and announcing chunks to tracker
  - `network.cpp/h` and `peer_handler.cpp/h` — connect to trackers and peers, basic socket helpers

System calls & libraries used (what and why)
---------------------------------------------
This project uses a small set of POSIX system calls and OpenSSL for hashing. Below is a condensed list with rationale.

- Socket API: `socket()`, `bind()`, `listen()`, `accept()`, `connect()`, `send()`, `recv()`, `setsockopt()`
  - Purpose: network communication (tracker-client and peer-to-peer chunk transfers). `listen()`/`accept()` in servers, `connect()` in clients.
  - Why: low-level control, portable across Unix-like systems and suitable for teaching/assignment code.

- File I/O: `open()`, `read()`, `write()`, `lseek()`, `close()`, `fstat()`
  - Purpose: reading local files in chunk-sized blocks, writing downloaded chunks into specific file offsets, and manipulating log files.
  - Why: deterministic behavior with file descriptors and easy atomic operations for writing/appending logs. `lseek()` is used to position file pointer to the correct chunk offset before read/write.

- Process/Signal: `signal()`
  - Purpose: handle Ctrl+C (SIGINT) to optionally perform a clean logout before exiting
  - Why: graceful shutdown so tracker state is updated (logout) and sockets closed.

- Threads & synchronization: `std::thread`, `std::mutex`, `std::lock_guard`
  - Purpose: concurrent peer listener thread and per-connection handler threads in tracker and client; protect shared maps and log files.
  - Why: simple portable C++ threading primitives are used for concurrency.

- Hashing (OpenSSL): `SHA1()` (from <openssl/sha.h>)
  - Purpose: compute per-chunk and concatenated file SHA1 values for integrity verification.
  - Why: SHA-1 is used here for assignment simplicity; OpenSSL provides a convenient implementation.

Implementation details & flows
----------------------------

Upload flow (client):
1. Client computes per-chunk SHA1s with `calculate_sha1(file_info,i,filepath)` and concatenates them into `root_hash`.
2. For each chunk the client sends `upload_file <gid> <filepath> <chunk_num> <userid> [root_hash]` to the tracker (root_hash only included with first chunk).
3. Tracker stores/updates `FileRecord` for the group and records which chunk indices each user has.

Download flow (client):
1. Client sends `download_file <gid> <filename> <dest_path>` to tracker.
2. Tracker responds with one or more peer entries formatted as `ip%port%path%dest_path%chunk_list%` (where `chunk_list` is comma separated).
3. Client parses response, builds `available_peers` and a `chunk_rarity` map.
4. Client creates `needed_chunks` and sorts by rarity (rarest-first). A simple bubble-style sort is used in the code.
5. For each needed chunk: connects to a peer, reads an initial peer-provided chunk SHA (newline-terminated), reads the chunk bytes, validates SHA, writes to the correct position with `lseek()`+`write()`, and then reports the newly acquired chunk back to tracker with `upload_file` so other peers learn about it.
6. When all chunks are available, client requests `getSHA` from the tracker to retrieve the server-side `root_hash` and compares it with its calculated concatenated SHA (via `fullfilesha`). If matching, download succeeded.

Tracker-side logout & cleanup
-----------------------------
- When the tracker receives `logout <userid>`, it removes the user from `logged_in_users` and searches each group's file list to remove `FileRecord`s that belong to that user so the user stops sharing files after logout.  Mutexes (`groups_mtx`, `login_mtx`) protect these operations.

Build & run
-----------
There are `Makefile`s in `client_files/` and `tracker_files/`. Typical steps:

Build tracker:
```
cd tracker_files
make
```
Run a tracker (example):
```
./tracker tracker.txt 1   # tracker 1 uses tracker.txt for config
./tracker tracker.txt 2   # tracker 2 if you want a second tracker
```

Build client:
```
cd client_files
make
```
Run a client (example):
```
./client <ClientIP>:<ClientPORT> ../tracker_files/tracker.txt
# e.g. ./client 172.17.0.1:8000 ../tracker_files/tracker.txt
```
Notes:
- The client starts a peer listener on `ClientPORT` to serve chunk requests to other peers. The client also attempts to register with the chosen tracker at startup.

Files of interest
-----------------
- `tracker_files/tracker.cpp` — tracker server, logging and request handling
- `tracker_files/tracker.txt` — tracker IP/port configuration (two entries)
- `client_files/client.cpp` — client main loop, send/receive to tracker, user input parsing
- `client_files/download_module.cpp` — core download algorithm (rarest-first), chunk transfer/parsing
- `client_files/upload_handler.cpp` — compute chunk hashes and announce chunks to tracker
- `client_files/sha_utils.cpp` — per-chunk SHA1 calculation and concatenated-file SHA
- `client_files/network.cpp/.h` — helper socket functions (connectToTracker/connectToPeer)
- `client_files/peer_handler.cpp` — peer server to serve chunks to other clients
- `client_files/utils.cpp` — logging helpers and small utilities

Design choices & rationale
-------------------------
- Using raw POSIX sockets and `read`/`write` gives transparent, low-level control for an educational project.
- Chunked transfers allow parallel downloads and partial availability (peers may contribute subsets of chunks).
- Rarest-first strategy improves availability of less-common chunks and helps avoid bottlenecks.
- Storing the concatenated full-file SHA (`root_hash`) on the tracker lets the tracker act as a single source of truth for final integrity verification.
- Logging is done with `open/write/close` (not iostream) and serialized with a mutex to keep logs consistent and simple to parse.

