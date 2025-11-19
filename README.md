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

### Step 1: Start the Name Server

```bash
./name_server
```

The Name Server starts on port **8080** by default. You should see:
```
Starting Name Server on port 8080...
[timestamp][NM] Name Server started successfully
```

### Step 2: Start Storage Server(s)

```bash
./storage_server <nm_port> <client_port> <nm_ip>
```

**Parameters:**
- `nm_port`: Port for Name Server communication (e.g., 9001)
- `client_port`: Port for client connections (e.g., 9002)
- `nm_ip`: IP address of Name Server (e.g., 127.0.0.1)

**Example:**
```bash
./storage_server 9001 9002 127.0.0.1
```

You can start multiple Storage Servers for load distribution. The Name Server will distribute files across available Storage Servers using round-robin.

### Step 3: Start Client(s)

```bash
./client
```

You'll be prompted to enter your username:
```
Enter your username: alice
Connecting to Name Server...
✓ Connected to Name Server as alice
```## Running the System

### Step 1: Start the Name Server

```bash
./name_server
```

The Name Server starts on port **8080** by default. You should see:
```
Starting Name Server on port 8080...
[timestamp][NM] Name Server started successfully
```

### Step 2: Start Storage Server(s)

```bash
./storage_server <nm_port> <client_port> <nm_ip>
```

**Parameters:**
- `nm_port`: Port for Name Server communication (e.g., 9001)
- `client_port`: Port for client connections (e.g., 9002)
- `nm_ip`: IP address of Name Server (e.g., 127.0.0.1)

**Example:**
```bash
./storage_server 9001 9002 127.0.0.1
```

You can start multiple Storage Servers for load distribution. The Name Server will distribute files across available Storage Servers using round-robin.

### Step 3: Start Client(s)

```bash
./client
```

You'll be prompted to enter your username:
```
Enter your username: alice
Connecting to Name Server...
✓ Connected to Name Server as alice
```

Multiple clients can run simultaneously with different usernames.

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

**Note**: Files in folders can be accessed using path notation: `folder/file.txt` or `folder/subfolder/file.txt`.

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

## License

This project is part of a course assignment. See course materials for licensing information.

## Authors

Course Project - Network File System Implementation

---

**Note**: This is a learning exercise designed to demonstrate understanding of distributed systems concepts, not a production-ready system. The requirements are intentionally simplified to focus on core distributed systems principles.
