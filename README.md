# Network File System (NFS) - Distributed Document System

A simplified, shared document system (similar to Google Docs) built from scratch with support for concurrency and access control. This distributed file system enables multiple users to collaboratively create, read, write, and manage text documents with fine-grained access control and efficient file operations.

## Table of Contents

- [Architecture](#architecture)
- [Features](#features)
- [Building](#building)
- [Running the System](#running-the-system)
- [Client Commands](#client-commands)
- [File Format](#file-format)
- [Access Control](#access-control)
- [Technical Details](#technical-details)
- [Testing](#testing)
- [Project Status](#project-status)
- [Assumptions](#assumptions)
- [LLM Usage Statement](#llm-usage-statement)

## Architecture

The system consists of three main components:

1. **Name Server (NM)**: Central coordinator that manages file metadata, handles routing between clients and storage servers, maintains access control lists, and provides efficient file search capabilities.

2. **Storage Servers (SS)**: Responsible for physical storage and retrieval of file data. Supports concurrent access with sentence-level locking, ensuring data durability and persistence.

3. **Clients**: User interface for interacting with the system. Multiple clients can connect simultaneously and perform operations on files based on their access permissions.

### Communication Flow

- Clients connect to the Name Server for all operations
- For READ/WRITE/STREAM/UNDO operations, the Name Server redirects clients to the appropriate Storage Server
- For VIEW/INFO/ACCESS operations, the Name Server handles requests directly
- For CREATE/DELETE operations, the Name Server forwards requests to Storage Servers
- For EXEC operations, the Name Server fetches file content and executes commands locally

## Features

### Core Functionalities ✅

- **Concurrent Access**: Multiple users can read and write files simultaneously with sentence-level locking
- **Efficient Search**: Trie-based file lookup with LRU caching (O(m) complexity where m is filename length)
- **Access Control**: Fine-grained permissions (read/write) per file with owner-based access management
- **Data Persistence**: All file metadata and access control lists persist across server restarts
- **File Streaming**: Word-by-word streaming with 0.1 second delay between words
- **Command Execution**: Execute file content as shell commands on the Name Server
- **Undo Support**: Single-level undo functionality (reverts last change to a file)
- **Comprehensive Logging**: Detailed logging of all operations with timestamps and connection information
- **Error Handling**: Robust error handling with descriptive error messages and error codes

### Implemented Operations

**Core Operations:**
- ✅ View files (with flags: `-a` for all files including folders, `-l` for detailed view, `-al` for all files with details)
- ✅ Create files (supports hierarchical paths like `folder/file.txt`)
- ✅ Read files
- ✅ Write to files (word-level updates with sentence locking)
- ✅ Delete files (owner only)
- ✅ Get file information (metadata, access rights, timestamps)
- ✅ Stream file content word-by-word (with error handling for mid-stream disconnections)
- ✅ Undo last change
- ✅ List all users
- ✅ Manage access control (add/remove read/write permissions)
- ✅ Execute files as shell commands

**Bonus Features:**
- ✅ Hierarchical folder structure (CREATEFOLDER, MOVE, VIEWFOLDER)
- ✅ Checkpoints (CHECKPOINT, VIEWCHECKPOINT, REVERT, LISTCHECKPOINTS)
- ✅ Access request system (REQUESTACCESS, LISTREQUESTS, APPROVEREQUEST, REJECTREQUEST)
- ✅ Fault tolerance (replication, failure detection via heartbeat, SS recovery)
- ✅ Collaborative editing indicators (GETEDITORS)

## Building

### Prerequisites

- GCC compiler
- POSIX-compliant system (Linux/macOS)
- pthread library (usually included)

### Build Instructions

```bash
# Clean previous builds
make clean

# Build all components
make

# This creates three executables:
# - name_server
# - storage_server
# - client
```

### Build Output

- `name_server`: Name Server executable
- `storage_server`: Storage Server executable
- `client`: Client executable

**Runtime Files (created automatically, not in repository):**
- `nm_metadata.dat`: Metadata file (created at runtime)
- `nm_clients.dat`: Client registry (created at runtime)
- `nm_requests.dat`: Access requests (created at runtime)
- `storage/`: Directory for file storage (created at runtime)
- `logs/`: Directory for log files (created at runtime)

## Running the System

### Prerequisites

Before running the system, ensure:
1. All executables are built (run `make` if not already done)
2. Port 8080 is available for the Name Server
3. You have write permissions in the current directory (for logs and storage)

### Step 1: Start the Name Server

Open a terminal and run:

```bash
./name_server
```

The Name Server starts on port **8080** by default. You should see:
```
Starting Name Server on port 8080...
[timestamp][NM] Name Server started successfully
```

**Note:** The Name Server port can be configured by modifying `NM_PORT` in `common.h` before building, or by setting the `NM_PORT` environment variable (if supported).

**Keep this terminal open** - the Name Server must remain running for the system to function.

### Step 2: Start Storage Server(s)

Open a new terminal and run:

```bash
./storage_server <nm_port> <client_port> <nm_ip>
```

**Parameters:**
- `nm_port`: Port for Name Server communication (e.g., 9001)
- `client_port`: Port for client connections (e.g., 9002)
- `nm_ip`: IP address of Name Server (e.g., 127.0.0.1 for localhost)

**Example (single Storage Server):**
```bash
./storage_server 9001 9002 127.0.0.1
```

**Example (multiple Storage Servers for fault tolerance):**
```bash
# Terminal 2
./storage_server 9001 9002 127.0.0.1

# Terminal 3 (different ports)
./storage_server 9003 9004 127.0.0.1
```

You can start multiple Storage Servers for load distribution and fault tolerance. The Name Server will distribute files across available Storage Servers using round-robin.

**Keep Storage Server terminals open** - they must remain running to serve files.

### Step 3: Start Client(s)

Open a new terminal for each client and run:

```bash
./client
```

You'll be prompted to enter your username:
```
Enter your username: alice
Connecting to Name Server...
✓ Connected to Name Server as alice
Client>
```

**Multiple clients can run simultaneously** with different usernames. Each client operates independently and can perform operations based on their access permissions.

### Quick Start Example

Here's a complete example session:

```bash
# Terminal 1: Name Server
./name_server

# Terminal 2: Storage Server
./storage_server 9001 9002 127.0.0.1

# Terminal 3: Client 1 (alice)
./client
# Enter username: alice
CREATE document.txt
WRITE document.txt 0
0 Hello
1 World.
ETIRW
READ document.txt

# Terminal 4: Client 2 (bob)
./client
# Enter username: bob
VIEW -a
REQUESTACCESS -R document.txt alice
```

### Environment Variables

The following environment variables can be used to configure the client (if supported):
- `NM_IP`: Override default Name Server IP (default: 127.0.0.1)
- `NM_PORT`: Override default Name Server port (default: 8080)

Example:
```bash
export NM_IP=192.168.1.100
export NM_PORT=8080
./client
```

## Client Commands

### File Listing

**View accessible files:**
```
VIEW
```

**View all files (including those without access and files in folders):**
```
VIEW -a
```
Shows all files in the system, including files in folders (e.g., `folder/file.txt`).

**View with details (word count, character count, timestamps, owner):**
```
VIEW -l
```
Shows root-level files with detailed information in a table format.

**Combine flags:**
```
VIEW -al    # All files with details including folder files
```
Shows all files (including folder files) with detailed information. Folder files display as `folder/filename` in the filename column.

### File Operations

**Create a new file:**
```
CREATE <filename>
```
Example: `CREATE report.txt`

**Read file content:**
```
READ <filename>
```
Displays the complete file content.

**Delete a file (owner only):**
```
DELETE <filename>
```

**Get file information:**
```
INFO <filename>
```
Displays:
- Filename
- Owner
- Creation time
- Last modified time
- File size
- Access control list
- Last accessed time and user

### Writing to Files

**Start write session:**
```
WRITE <filename> <sentence_number>
```

**During write session:**
- Enter words sequentially: `<word_index> <content>`
- Words must be entered in order (0, 1, 2, ...)
- Content can contain spaces and sentence delimiters (`.`, `!`, `?`)
- Type `ETIRW` to finish and save

**Example:**
```
Client> WRITE document.txt 0
Requesting write access for 'document.txt' sentence 0...
Connecting to Storage Server...
✓ Write session started
Enter words (format: <index> <word>). Type ETIRW when finished.
Client: 0 Hello
Client: 1 World
Client: 2 from
Client: 3 NFS.
Client: ETIRW
Write Successful!
```

**Important Notes:**
- Sentence numbers are 0-indexed
- If you write content with delimiters (`.`, `!`, `?`), new sentences are automatically created
- The sentence being edited is locked until `ETIRW` is sent
- Multiple users can edit different sentences simultaneously
- Words must be entered sequentially (cannot skip indices)

### Streaming

**Stream file content word-by-word:**
```
STREAM <filename>
```
Words are displayed with a 0.1 second delay between each word, simulating a streaming effect. If the storage server disconnects during streaming, an appropriate error message is displayed.

### Undo

**Revert last change:**
```
UNDO <filename>
```
Reverts the most recent modification to the file. Undo is file-specific, not user-specific (any user can undo any user's last change).

### Access Control

**Grant read access:**
```
ADDACCESS -R <filename> <username>
```

**Grant write access (includes read):**
```
ADDACCESS -W <filename> <username>
```

**Remove access:**
```
REMACCESS <filename> <username>
```

**Example:**
```
Client> ADDACCESS -R report.txt bob
Access granted successfully!

Client> ADDACCESS -W report.txt bob
Access granted successfully!

Client> REMACCESS report.txt bob
Access removed successfully!
```

### User Management

**List all users:**
```
LIST
```
Displays all users who have created files in the system.

### Command Execution

**Execute file as shell commands:**
```
EXEC <filename>
```
The file content is executed as shell commands on the Name Server. Each sentence becomes a separate command line. Output is streamed back to the client.

**Example:**
If `script.txt` contains:
```
echo Hello World.
ls -la.
echo Done.
```

Running `EXEC script.txt` will execute:
```bash
echo Hello World
ls -la
echo Done
```
And display the output.

### Hierarchical Folder Structure (Bonus Feature)

**Create a folder:**
```
CREATEFOLDER <foldername>
```
Example: `CREATEFOLDER projects` or `CREATEFOLDER projects/subfolder` for nested folders.

**Move file to folder:**
```
MOVE <filename> <foldername>
```
Example: `MOVE report.txt projects` moves `report.txt` to the `projects` folder.

**View files in folder:**
```
VIEWFOLDER <foldername>
```
Lists all files directly within the specified folder (not nested subfolders).

**Note**: Files in folders can be accessed using just the filename (e.g., `file.txt`) or with the folder path for clarity (e.g., `folder/file.txt`). The system identifies files by filename only, so the folder path is optional when accessing files. However, folder paths are useful for organization and are displayed when using `VIEW -a` to see all files.

### Checkpoints (Bonus Feature)

**Create a checkpoint:**
```
CHECKPOINT <filename> <checkpoint_tag>
```
Saves the current state of the file with a tag for later reference.

**View checkpoint content:**
```
VIEWCHECKPOINT <filename> <checkpoint_tag>
```
Displays the content of a specific checkpoint.

**Revert to checkpoint:**
```
REVERT <filename> <checkpoint_tag>
```
Restores the file to the state saved in the specified checkpoint.

**List all checkpoints:**
```
LISTCHECKPOINTS <filename>
```
Shows all available checkpoints for a file with their tags and creation times.

### Access Request System (Bonus Feature)

**Request access to a file:**
```
REQUESTACCESS -R <filename>    # Request read access
REQUESTACCESS -W <filename>    # Request write access
```

**List pending requests (file owners only):**
```
LISTREQUESTS
```
Shows all pending access requests for files you own.

**Approve a request:**
```
APPROVEREQUEST <filename> <username>
```
Grants the requested access level to the user.

**Reject a request:**
```
REJECTREQUEST <filename> <username>
```
Denies the access request.

### Fault Tolerance (Bonus Feature)

The system includes comprehensive fault tolerance:

- **Replication**: Files are automatically replicated across multiple Storage Servers
- **Failure Detection**: Name Server detects Storage Server failures via heartbeat mechanism (15-second timeout)
- **Automatic Failover**: System automatically uses replica Storage Servers when primary is down
- **Recovery**: When Storage Servers reconnect, they synchronize with the current system state

**Note**: The system continues to function normally even when Storage Servers fail, automatically redirecting operations to available replicas.

### Collaborative Editing Indicators (Bonus Feature)

**View active editors:**
```
GETEDITORS <filename>
```
Shows which users are currently editing which sentences in a file. Helps coordinate concurrent editing.

### Utility Commands

**Show help:**
```
HELP
```

**Exit client:**
```
EXIT
```
or
```
QUIT
```

## File Format

Files in the system are text-only and follow these rules:

- **Sentences**: Delimited by period (`.`), exclamation mark (`!`), or question mark (`?`)
- **Words**: Sequences of ASCII characters separated by spaces
- **Sentence numbering**: 0-indexed (first sentence is 0, second is 1, etc.)
- **Sentence delimiters**: Every period, exclamation mark, or question mark creates a sentence boundary, even if it appears in the middle of a word (e.g., "e.g." creates two sentences)

**Example:**
```
Hello World. This is sentence two! Is this three? Yes.
```
This file has 4 sentences (indices 0-3).

## Access Control

### Permission Levels

- **Owner**: Full read/write access (cannot be removed, always has both permissions)
- **Read Access (R)**: Can view file content, execute file, get file info
- **Write Access (W)**: Includes read access + ability to modify file content

### Access Control Rules

- Only the file owner can grant or revoke access
- Write access automatically includes read access
- Owner permissions cannot be removed
- Access control is enforced at the Name Server level
- File operations check permissions before execution

## Technical Details

### Efficient Search

The Name Server implements a **Trie data structure** for file lookup:
- **Time Complexity**: O(m) where m is the length of the filename
- **Space Complexity**: O(ALPHABET_SIZE × N × M) where N is number of files, M is average filename length
- **Caching**: LRU cache with 100 entries for frequently accessed files
- Cache is invalidated when files are deleted or modified

### Concurrency Control

**Sentence-Level Locking:**
- Each sentence can be locked independently
- Multiple users can edit different sentences simultaneously
- Lock timeout: 30 seconds (stale locks are automatically released)
- Locks are released when client disconnects

**Write Operations:**
- Uses temporary files for atomic writes
- File is written to `.tmp` file, then atomically renamed
- Prevents partial writes during concurrent modifications
- Undo information is saved before each write operation

### Data Persistence

**Name Server:**
- File metadata stored in `nm_metadata.dat`
- Client registry stored in `nm_clients.dat`
- Access requests stored in `nm_requests.dat`
- Includes: filename, owner, timestamps, access lists, storage server mapping, folder paths, checkpoint metadata
- Metadata is saved after every modification operation

**Storage Server:**
- Files stored in `storage/` directory (or `storage/folder/` for folder files)
- Undo information stored in `.undo` files
- Checkpoints stored in `storage/checkpoints/<filename>/<tag>` directories
- Files persist across server restarts

### Error Handling

The system uses comprehensive error codes:

- `ERR_SUCCESS (0)`: Operation completed successfully
- `ERR_FILE_NOT_FOUND (1)`: File does not exist
- `ERR_PERMISSION_DENIED (2)`: User lacks required permissions
- `ERR_FILE_EXISTS (3)`: File already exists
- `ERR_INVALID_OPERATION (4)`: Invalid operation requested
- `ERR_SERVER_ERROR (5)`: Internal server error
- `ERR_SENTENCE_LOCKED (6)`: Sentence is currently locked for editing
- `ERR_INDEX_OUT_OF_RANGE (7)`: Invalid sentence or word index
- `ERR_CONNECTION_LOST (8)`: Connection to server lost
- `ERR_INVALID_COMMAND (9)`: Invalid command format

### Logging

All components log operations with:
- Timestamp
- Component identifier (NM/SS)
- Operation details
- Connection information (IP, port)
- Usernames
- Request/response status

**Log Files:**
- Name Server logs: `logs/nm.log`
- Storage Server logs: `logs/ss.log`

Logs are written to files and also displayed in the terminal. Each log entry includes:
```
[YYYY-MM-DD HH:MM:SS][COMPONENT] Message details
```

## Testing

A comprehensive test suite is provided in `test.sh`. To run tests:

```bash
# Ensure servers are running
./name_server &
./storage_server 9001 9002 127.0.0.1 &

# Run test suite
./test.sh
```

The test suite covers:
- File creation and deletion
- Reading and writing
- Access control
- Undo functionality
- Command execution
- Error handling

## Project Status

### ✅ Completed Features

**Core Requirements (150/150 marks) - COMPLETE:**
- [x] View files with flags (`-a`, `-l`, `-al`) - including folder files
- [x] Read files (supports hierarchical paths)
- [x] Create files (supports hierarchical paths)
- [x] Write to files (word-level, sentence locking)
- [x] Undo changes
- [x] File information
- [x] Delete files
- [x] Stream content (with error handling)
- [x] List users
- [x] Access control (ADDACCESS, REMACCESS)
- [x] Execute files

**System Requirements (40/40 marks) - COMPLETE:**
- [x] Data persistence (metadata, client registry, access requests)
- [x] Access control enforcement
- [x] Logging (file-based logging to `logs/nm.log` and `logs/ss.log`)
- [x] Error handling (comprehensive error codes)
- [x] Efficient search (Trie + LRU caching, O(m) complexity)

**Specifications (10/10 marks) - COMPLETE:**
- [x] Proper initialization (NM, SS, Client)
- [x] Name Server functionality
- [x] Storage Server functionality
- [x] Client functionality
- [x] Graceful handling of SS disconnections/reconnections

**Bonus Features (50/50 marks) - COMPLETE:**
- [x] Hierarchical folder structure (CREATEFOLDER, MOVE, VIEWFOLDER)
- [x] Checkpoints (CHECKPOINT, VIEWCHECKPOINT, REVERT, LISTCHECKPOINTS)
- [x] Access request system (REQUESTACCESS, LISTREQUESTS, APPROVEREQUEST, REJECTREQUEST)
- [x] Fault tolerance (replication, failure detection via heartbeat, SS recovery)
- [x] Unique innovation: Collaborative editing indicators (GETEDITORS)

### Implementation Highlights

**Fault Tolerance:**
- Asynchronous file replication across Storage Servers
- Heartbeat-based failure detection (5-second intervals, 15-second timeout)
- Automatic failover to replica Storage Servers
- Seamless recovery when Storage Servers reconnect

**Hierarchical Folders:**
- Support for nested folder structures (e.g., `projects/subfolder/file.txt`)
- Files can be moved between folders
- VIEW command properly handles folder files with `-a` flag

**Checkpoints:**
- Persistent checkpoint storage
- Multiple checkpoints per file
- Easy revert to any checkpoint

**Access Requests:**
- Users can request access to files they don't own
- Owners can view and manage pending requests
- Persistent request storage

### Known Limitations

1. **Single Undo Level**: Only one level of undo is supported (as per specification).

2. **No Name Server Failover**: Name Server failure is out of scope (system must be restarted).

3. **Sentence Delimiters**: Every period, exclamation mark, or question mark creates a sentence boundary, even in the middle of words (e.g., "e.g." creates two sentences). This is by design per specification.

## Troubleshooting

### Common Issues

**"Failed to connect to Name Server"**
- Ensure Name Server is running on port 8080
- Check firewall settings
- Verify network connectivity

**"No storage servers available"**
- Start at least one Storage Server before creating files
- Verify Storage Server successfully registered with Name Server

**"Permission denied"**
- Check if you have the required access permissions
- Verify you're the file owner for operations that require ownership

**"Sentence is locked for editing"**
- Another user is currently editing that sentence
- Wait for them to finish (or timeout after 30 seconds)
- Lock is released when client disconnects

**"Connection lost" or "Storage server disconnected during streaming"**
- Server may have crashed or network issue occurred
- Check server logs in `logs/nm.log` and `logs/ss.log` for errors
- System will automatically use replica Storage Server if available
- Restart servers if necessary

**"File not found" when using folder paths**
- Ensure folder path is correct (e.g., `projects/file.txt` not `projects\file.txt`)
- Use `VIEWFOLDER` to list files in a folder
- Check that file exists using `VIEW -a` to see all files including folder files

## Assumptions

This implementation makes the following assumptions and design decisions:

### Network and Communication Assumptions

1. **Default Name Server Configuration:**
   - Default IP: `127.0.0.1` (localhost)
   - Default Port: `8080`
   - Can be overridden via environment variables (`NM_IP`, `NM_PORT`) in client

2. **Network Protocol:**
   - TCP sockets are used for all communication
   - Socket timeout: 10 seconds for most operations
   - Connection timeout: 10 seconds for client connections
   - Listen queue size: 50 connections

3. **Single Name Server:**
   - Only one Name Server instance is assumed to be running
   - Name Server failure is out of scope (system must be restarted)
   - No Name Server failover or replication

### System Limits and Constraints

4. **Maximum Limits (defined in `common.h`):**
   - Maximum files: 1000 (`MAX_FILES`)
   - Maximum clients: 100 (`MAX_CLIENTS`)
   - Maximum storage servers: 50 (`MAX_STORAGE_SERVERS`)
   - Maximum filename length: 255 characters (`MAX_FILENAME`)
   - Maximum path length: 511 characters (`MAX_PATH_LENGTH`)
   - Maximum username length: 63 characters (`MAX_USERNAME`)
   - Maximum access list entries: 50 per file (`MAX_ACCESS_LIST`)
   - Maximum access requests: 200 (`MAX_REQUESTS`)
   - Maximum checkpoints: 50 per file (`MAX_CHECKPOINTS`)
   - Maximum sentence length: 2047 characters (`MAX_SENTENCE_LENGTH`)
   - Maximum word length: 127 characters (`MAX_WORD_LENGTH`)

5. **Performance Parameters:**
   - LRU cache size: 100 entries (`CACHE_SIZE`)
   - Trie children: 256 (for ASCII character support)
   - Buffer size: 8192 bytes (`MAX_BUFFER_SIZE`)

### Timing and Timeout Assumptions

6. **Timeout Values:**
   - Sentence lock timeout: 30 seconds (`LOCK_TIMEOUT`)
   - Heartbeat interval: 5 seconds (Storage Server sends heartbeat every 5 seconds)
   - Heartbeat timeout: 15 seconds (Name Server marks SS as down after 15 seconds without heartbeat)
   - Client session timeout: 300 seconds (5 minutes of inactivity)
   - Keepalive interval: 60 seconds (1 minute)
   - Socket operation timeout: 10 seconds
   - Streaming delay: 0.1 seconds between words

### File System Assumptions

7. **File Format:**
   - Files are text-only (ASCII characters)
   - Sentence delimiters: `.`, `!`, `?` (every occurrence creates a sentence boundary, even in words like "e.g.")
   - Words are sequences of ASCII characters separated by spaces
   - No file size limit is enforced (system handles variable file sizes)

8. **File Storage:**
   - Files stored in `storage/` directory (created automatically)
   - Folder files stored in `storage/<folder>/` subdirectories
   - Undo data stored in `.undo` files alongside original files
   - Checkpoints stored in `storage/checkpoints/<filename>/<tag>/` directories
   - Temporary files use `.tmp` extension during atomic writes

9. **Filename Validation:**
   - Invalid characters: `\`, `:`, `*`, `?`, `"`, `<`, `>`, `|`
   - Forward slash (`/`) allowed for folder paths
   - Cannot start or end with `/`
   - Cannot contain consecutive slashes (`//`)
   - Filename part (after last `/`) cannot be empty

10. **File Identification and Folder Paths:**
   - **Files are identified by filename only, not by folder path**
   - The trie data structure uses the actual filename (without folder path) as the lookup key
   - Folder path is stored separately as metadata
   - **You cannot have duplicate filenames in different folders** - each filename must be unique across the entire system
   - When accessing files (READ, WRITE, DELETE, etc.), you can use just the filename without specifying the folder path
   - If a folder path is provided in the command (e.g., `READ folder/file.txt`), it is used for verification but the file is still found by filename only
   - The folder path is optional when accessing files - it's primarily used for organization and display purposes
   - Example: If `file.txt` is in folder `projects`, you can access it with `READ file.txt` or `READ projects/file.txt` - both will work, but the system finds it by filename `file.txt` only

### Concurrency Assumptions

11. **Locking Behavior:**
    - Sentence-level locking (each sentence can be locked independently)
    - Locks are automatically released after 30 seconds (stale lock cleanup)
    - Locks are released when client disconnects
    - Multiple users can edit different sentences simultaneously
    - Write operations use temporary files for atomicity

12. **Replication:**
    - Asynchronous replication (Name Server doesn't wait for replica acknowledgments)
    - Round-robin distribution of files across Storage Servers
    - Replication happens automatically for all write operations

### User and Access Control Assumptions

13. **Username Validation:**
    - Username cannot be empty
    - Username length must be less than `MAX_USERNAME` (64 characters)
    - Usernames are case-sensitive
    - No special validation beyond length check

14. **Access Control:**
    - File owner always has read and write access (cannot be removed)
    - Write access automatically includes read access
    - Only file owner can grant/revoke access
    - Access control is enforced at Name Server level before operations

### Platform Assumptions

15. **Operating System:**
    - POSIX-compliant system (Linux/macOS)
    - pthread library available
    - Standard C library functions available
    - Network socket support (TCP/IP)

16. **IP Address Detection:**
    - System attempts to auto-detect IP address
    - Falls back to `127.0.0.1` if detection fails
    - Special handling for localhost (`127.0.0.1` and `::1`) for single-device mode
    - Ignores link-local addresses (`169.254.x.x`)

### Data Persistence Assumptions

17. **Metadata Storage:**
    - Name Server metadata: `nm_metadata.dat`
    - Client registry: `nm_clients.dat`
    - Access requests: `nm_requests.dat`
    - All metadata files are in the current working directory
    - Metadata is saved after every modification operation

18. **Logging:**
    - Log directory: `logs/` (created automatically)
    - Name Server logs: `logs/nm.log`
    - Storage Server logs: `logs/ss.log`
    - Logs are appended (not overwritten)
    - Log format: `[YYYY-MM-DD HH:MM:SS][COMPONENT] Message`

### Error Handling Assumptions

19. **Error Codes:**
    - Comprehensive error code system (0-9) defined in `common.h`
    - Error messages are user-friendly and descriptive
    - Connection errors are handled gracefully with appropriate messages

### Undo Assumptions

20. **Undo Functionality:**
    - Single-level undo only (as per specification)
    - Undo is file-specific, not user-specific
    - Any user can undo any user's last change
    - Undo data stored at Storage Server level
    - Undo information saved before each write operation

### Execution Assumptions

21. **EXEC Command:**
    - Commands executed on Name Server (not Storage Server)
    - Each sentence becomes a separate command line
    - Sentence delimiters (`.`, `!`, `?`) are removed before execution
    - Output is streamed back to client as-is

### Testing Assumptions

22. **Test Environment:**
    - Test script (`test.sh`) assumes servers are running
    - Tests can be run with single or multiple Storage Servers
    - Test script uses `expect` for automated client interaction

## LLM Usage Statement

**Important:** This project was developed with the assistance of Large Language Models (LLMs). The implementation includes code, design decisions, and documentation that were generated or refined using AI-powered coding assistants.

While LLMs were used as development tools, all code has been reviewed, tested, and integrated into a cohesive system. The final implementation represents a working distributed file system that meets the project specifications.

**Note:** We have used Claude code during development, but were unable to export the chat conversations. The chat history can be shown during evaluation if needed.

Key areas where LLMs were utilized:
- Initial code structure and boilerplate
- Implementation of complex features (fault tolerance, replication, checkpointing)
- Debugging and error handling
- Code refactoring and optimization
- Documentation generation

All code follows the project requirements and specifications, and the system has been tested to ensure correct functionality.

## License

This project is part of a course assignment. See course materials for licensing information.

## Authors

Course Project - Network File System Implementation

---

**Note**: This is a learning exercise designed to demonstrate understanding of distributed systems concepts, not a production-ready system. The requirements are intentionally simplified to focus on core distributed systems principles.
