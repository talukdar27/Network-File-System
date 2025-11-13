# Network File System (NFS) Implementation

A distributed network file system with concurrent access control, efficient file search, and persistence.

## Architecture

The system consists of three main components:

1. **Name Server (NM)**: Central coordinator managing file metadata and routing
2. **Storage Servers (SS)**: Physical storage of files with concurrent access support
3. **Clients**: User interface for file operations

## Features

- ✅ Concurrent read/write operations with sentence-level locking
- ✅ Efficient file search using Trie data structure (O(log N))
- ✅ Access control lists (ACL) per file
- ✅ Data persistence across server restarts
- ✅ File streaming with word-by-word delivery
- ✅ Command execution from files
- ✅ Undo functionality (one level)
- ✅ Comprehensive logging and error handling

## Building

```bash
make clean
make
```

## Running the System

### 1. Start Name Server

```bash
./name_server
```

The name server starts on port 8080 by default.

### 2. Start Storage Server(s)

```bash
./storage_server <nm_port> <client_port> <nm_ip>
```

Example:
```bash
./storage_server 9001 9002 127.0.0.1
```

- `nm_port`: Port for Name Server communication
- `client_port`: Port for client connections
- `nm_ip`: IP address of Name Server

### 3. Start Client(s)

```bash
./client
```

You'll be prompted to enter your username.

## Client Commands

### File Operations

- `VIEW [-a] [-l]` - List files
  - `-a`: Show all files (including no-access files)
  - `-l`: Show detailed information

- `CREATE <filename>` - Create new file
- `READ <filename>` - Read file content
- `DELETE <filename>` - Delete file (owner only)

### Writing to Files

```
WRITE <filename> <sentence_number>
```

Then enter words sequentially:
```
0 word1
1 word2
2 word3
DONE
```

**Important**:
- Words must be entered sequentially starting from index 0
- Use `DONE` to finish writing
- Sentence numbers are 0-indexed

Example:
```
Client> WRITE test.txt 0
Enter words (format: <index> <word>). Type DONE when finished.
Client: 0 Hello
Client: 1 World
Client: 2 from
Client: 3 NFS.
Client: DONE
Write Successful!
```

### Other Operations

- `INFO <filename>` - Show file metadata
- `STREAM <filename>` - Stream content word-by-word
- `UNDO <filename>` - Revert last change
- `EXEC <filename>` - Execute file as shell commands

### Access Control

- `ADDACCESS -R <filename> <username>` - Grant read access
- `ADDACCESS -W <filename> <username>` - Grant write access
- `REMACCESS <filename> <username>` - Remove access

### User Management

- `LIST` - Show all registered users

### Utility

- `HELP` - Show command help
- `EXIT` - Quit client

## File Format

Files are text-only and organized as:
- **Sentences**: Delimited by `.`, `!`, or `?`
- **Words**: Separated by spaces
- **Sentence numbering**: 0-indexed

## Access Control

- **Owner**: Full read/write access (cannot be removed)
- **Read access**: Can view file content
- **Write access**: Includes read access + modification rights

## Technical Details

### Efficient Search

The Name Server uses a Trie data structure for O(m) file lookup where m is the length of the filename.

### Concurrency

- **Sentence-level locking**: Multiple users can edit different sentences simultaneously
- **Global file lock**: Prevent




The only minor difference is using .undo files instead of "swap files" for concurrent handling, which achieves the same goal and is arguably better.

❌ SS has no local metadata → Relies entirely on NM
What Would Make It 100%?
If you want that extra 10%, you'd need:
Option 1: SS Maintains Shadow Metadata
Option 2: Periodic NM-SS Metadata Sync

Next --> Fix Write, there are possibilities to improve exec, we can do logging in files instead of terminal