
#ifndef COMMON_H
#define COMMON_H

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <pthread.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <time.h>
#include <errno.h>
#include <sys/stat.h>
#include <dirent.h>
#include <fcntl.h>

#define MAX_BUFFER_SIZE 8192
#define MAX_PATH_LENGTH 512
#define MAX_FILENAME 256
#define MAX_USERNAME 64
#define MAX_CLIENTS 100
#define MAX_STORAGE_SERVERS 50
#define MAX_FILES 1000
#define MAX_SENTENCE_LENGTH 2048
#define MAX_WORD_LENGTH 128
#define MAX_ACCESS_LIST 50
#define MAX_REQUESTS 200
#define MAX_CHECKPOINTS 50

// Network constants
#define NM_PORT 8080  // Default Name Server port

// Logging constants
#define LOG_DIR "logs"
#define NM_LOG_FILE "logs/nm.log"
#define SS_LOG_FILE "logs/ss.log"

// Error codes
#define ERR_SUCCESS 0
#define ERR_FILE_NOT_FOUND 1
#define ERR_PERMISSION_DENIED 2
#define ERR_FILE_EXISTS 3
#define ERR_INVALID_OPERATION 4
#define ERR_SERVER_ERROR 5
#define ERR_SENTENCE_LOCKED 6
#define ERR_INDEX_OUT_OF_RANGE 7
#define ERR_CONNECTION_LOST 8
#define ERR_INVALID_COMMAND 9

// Operation types
#define OP_VIEW 1
#define OP_READ 2
#define OP_CREATE 3
#define OP_WRITE 4
#define OP_DELETE 5
#define OP_INFO 6
#define OP_STREAM 7
#define OP_LIST_USERS 8
#define OP_ADD_ACCESS 9
#define OP_REM_ACCESS 10
#define OP_EXEC 11
#define OP_UNDO 12
#define OP_REGISTER_SS 13
#define OP_REGISTER_CLIENT 14
#define OP_ACK 15
#define OP_ERROR 16
#define OP_REQUEST_ACCESS 17
#define OP_LIST_REQUESTS 18
#define OP_APPROVE_REQUEST 19
#define OP_REJECT_REQUEST 20
#define OP_CHECKPOINT 21
#define OP_VIEWCHECKPOINT 22
#define OP_REVERT 23
#define OP_LISTCHECKPOINTS 24
#define OP_CREATEFOLDER 25
#define OP_MOVE 26
#define OP_VIEWFOLDER 27
#define OP_HEARTBEAT 28
#define OP_SYNC_FILE 29
#define OP_GET_FILE_LIST 30
#define OP_GET_EDITORS 31

// Access permissions
#define ACCESS_NONE 0
#define ACCESS_READ 1
#define ACCESS_WRITE 2

typedef struct {
    char username[MAX_USERNAME];
    int permission; // ACCESS_READ or ACCESS_WRITE
} AccessEntry;

typedef struct {
    char tag[MAX_FILENAME];
    time_t created;
    char created_by[MAX_USERNAME];
    long size;
} CheckpointMetadata;

typedef struct {
    char filename[MAX_FILENAME];
    char owner[MAX_USERNAME];
    time_t created;
    time_t last_modified;
    time_t last_accessed;
    char last_accessed_by[MAX_USERNAME];
    long size;
    AccessEntry access_list[MAX_ACCESS_LIST];
    int access_count;
    int ss_index; // Storage server index
    int replica_ss_index; // Replica storage server index (-1 if no replica)
    CheckpointMetadata checkpoints[MAX_CHECKPOINTS];
    int checkpoint_count;
    char folder_path[MAX_PATH_LENGTH]; // Empty string means root level
} FileMetadata;

typedef struct {
    int operation;
    char username[MAX_USERNAME];
    char filename[MAX_FILENAME];
    char data[MAX_BUFFER_SIZE];
    int flags; // For VIEW command flags
    int sentence_num;
    int word_index;
    int error_code;
} Message;

typedef struct {
    char ip[INET_ADDRSTRLEN];
    int nm_port;
    int client_port;
    char accessible_paths[MAX_FILES][MAX_PATH_LENGTH];
    int num_paths;
    int is_active;
    time_t last_heartbeat; // Last heartbeat timestamp
} StorageServerInfo;

typedef struct {
    char ip[INET_ADDRSTRLEN];
    int port;
    char username[MAX_USERNAME];
    int is_active;
} ClientInfo;

typedef struct {
    char filename[MAX_FILENAME];
    char requester[MAX_USERNAME];
    int requested_permission; // ACCESS_READ or ACCESS_WRITE
    time_t requested_at;
    int status; // 0=pending, 1=approved, 2=rejected
} AccessRequest;

typedef struct {
    char folder_path[MAX_PATH_LENGTH];
    char owner[MAX_USERNAME];
    time_t created;
} FolderMetadata;

// Logging functions
void log_message(const char *component, const char *format, ...);
void get_timestamp(char *buffer, size_t size);
const char* get_error_string(int error_code);
void init_logging(const char *component);
void cleanup_logging(const char *component);

// Network helper functions
int is_valid_ip(const char *ip, const char *nm_ip);
int send_complete_message(int sock, const Message *msg);
int recv_complete_message(int sock, Message *msg);
void set_socket_timeout(int sock, int seconds);

#endif