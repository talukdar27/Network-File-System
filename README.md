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

- ✅ View files (with flags: `-a` for all files, `-l` for detailed view)
- ✅ Create files
- ✅ Read files
- ✅ Write to files (word-level updates with sentence locking)
- ✅ Delete files (owner only)
- ✅ Get file information (metadata, access rights, timestamps)
- ✅ Stream file content word-by-word
- ✅ Undo last change
- ✅ List all users
- ✅ Manage access control (add/remove read/write permissions)
- ✅ Execute files as shell commands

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
- `nm_metadata.dat`: Metadata file (created at runtime)
- `storage/`: Directory for file storage (created at runtime)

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
```

Multiple clients can run simultaneously with different usernames.

## Client Commands

### File Listing

**View accessible files:**
```
VIEW
```

**View all files (including those without access):**
```
VIEW -a
```

**View with details (word count, character count, timestamps, owner):**
```
VIEW -l
```

**Combine flags:**
```
VIEW -al    # All files with details
```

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
Words are displayed with a 0.1 second delay between each word, simulating a streaming effect.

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
- Includes: filename, owner, timestamps, access lists, storage server mapping
- Metadata is saved after every modification operation

**Storage Server:**
- Files stored in `storage/` directory
- Undo information stored in `.undo` files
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

Logs are currently displayed in the terminal. Each log entry includes:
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

All core requirements (150 marks) are implemented:
- [x] View files with flags
- [x] Read files
- [x] Create files
- [x] Write to files (word-level, sentence locking)
- [x] Undo changes
- [x] File information
- [x] Delete files
- [x] Stream content
- [x] List users
- [x] Access control
- [x] Execute files

All system requirements (40 marks) are implemented:
- [x] Data persistence
- [x] Access control enforcement
- [x] Logging (terminal output)
- [x] Error handling
- [x] Efficient search (Trie + caching)

All specifications (10 marks) are implemented:
- [x] Proper initialization
- [x] Name Server functionality
- [x] Storage Server functionality
- [x] Client functionality

### ⚠️ Known Limitations / Future Work

1. **File-based Logging**: Currently logs are printed to terminal. File-based logging to `logs/` directory can be added for better persistence.

2. **Bonus Features** (Optional - 50 marks):
   - [ ] Hierarchical folder structure (CREATEFOLDER, MOVE, VIEWFOLDER)
   - [ ] Checkpoints (CHECKPOINT, VIEWCHECKPOINT, REVERT, LISTCHECKPOINTS)
   - [ ] Access request system (users can request access, owners approve/reject)
   - [ ] Fault tolerance (replication, failure detection, SS recovery)
   - [ ] Unique innovation features

3. **Single Undo Level**: Only one level of undo is supported (as per specification).

4. **No Name Server Failover**: Name Server failure is out of scope (system must be restarted).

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

**"Connection lost"**
- Server may have crashed or network issue occurred
- Check server logs for errors
- Restart servers if necessary

## License

This project is part of a course assignment. See course materials for licensing information.

## Authors

Course Project - Network File System Implementation

---

**Note**: This is a learning exercise designed to demonstrate understanding of distributed systems concepts, not a production-ready system. The requirements are intentionally simplified to focus on core distributed systems principles.
