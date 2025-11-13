
#include "common.h"
#include <stdarg.h>
#include <stdio.h>
#include <time.h>

// Global state for file-based logging
static FILE *nm_log_file = NULL;
static FILE *ss_log_file = NULL;
static pthread_mutex_t nm_log_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t ss_log_mutex = PTHREAD_MUTEX_INITIALIZER;

void get_timestamp(char *buffer, size_t size) {
    time_t now = time(NULL);
    struct tm *tm_info = localtime(&now);
    strftime(buffer, size, "%Y-%m-%d %H:%M:%S", tm_info);
}

void init_logging(const char *component) {
    // Create logs directory if it doesn't exist
    mkdir(LOG_DIR, 0777);
    
    if(strcmp(component, "NM") == 0 && nm_log_file == NULL) {
        nm_log_file = fopen(NM_LOG_FILE, "a");
        if(!nm_log_file) {
            // Fallback: continue without file logging
            fprintf(stderr, "Warning: Could not open %s, logging to terminal only\n", NM_LOG_FILE);
        }
    } else if(strcmp(component, "SS") == 0 && ss_log_file == NULL) {
        ss_log_file = fopen(SS_LOG_FILE, "a");
        if(!ss_log_file) {
            fprintf(stderr, "Warning: Could not open %s, logging to terminal only\n", SS_LOG_FILE);
        }
    }
}

void cleanup_logging(const char *component) {
    if(strcmp(component, "NM") == 0 && nm_log_file) {
        pthread_mutex_lock(&nm_log_mutex);
        fclose(nm_log_file);
        nm_log_file = NULL;
        pthread_mutex_unlock(&nm_log_mutex);
    } else if(strcmp(component, "SS") == 0 && ss_log_file) {
        pthread_mutex_lock(&ss_log_mutex);
        fclose(ss_log_file);
        ss_log_file = NULL;
        pthread_mutex_unlock(&ss_log_mutex);
    }
}

void log_message(const char *component, const char *format, ...) {
    char timestamp[64];
    get_timestamp(timestamp, sizeof(timestamp));
    
    // Format message to buffer first
    char message_buffer[MAX_BUFFER_SIZE];
    va_list args;
    va_start(args, format);
    vsnprintf(message_buffer, sizeof(message_buffer), format, args);
    va_end(args);
    
    // Determine which mutex and file to use
    pthread_mutex_t *log_mutex = NULL;
    FILE *log_file = NULL;
    
    if(strcmp(component, "NM") == 0) {
        log_mutex = &nm_log_mutex;
        log_file = nm_log_file;
    } else if(strcmp(component, "SS") == 0) {
        log_mutex = &ss_log_mutex;
        log_file = ss_log_file;
    }
    
    // Thread-safe file write
    if(log_mutex && log_file) {
        pthread_mutex_lock(log_mutex);
        fprintf(log_file, "[%s][%s] %s\n", timestamp, component, message_buffer);
        fflush(log_file); // Ensure immediate write
        pthread_mutex_unlock(log_mutex);
    }
    
    // Always print to terminal (backward compatibility)
    printf("[%s][%s] %s\n", timestamp, component, message_buffer);
    fflush(stdout);
}

const char* get_error_string(int error_code) {
    switch(error_code) {
        case ERR_SUCCESS: return "Success";
        case ERR_FILE_NOT_FOUND: return "File not found";
        case ERR_PERMISSION_DENIED: return "Permission denied";
        case ERR_FILE_EXISTS: return "File already exists";
        case ERR_INVALID_OPERATION: return "Invalid operation";
        case ERR_SERVER_ERROR: return "Server error";
        case ERR_SENTENCE_LOCKED: return "Sentence is locked for editing";
        case ERR_INDEX_OUT_OF_RANGE: return "Index out of range";
        case ERR_CONNECTION_LOST: return "Connection lost";
        case ERR_INVALID_COMMAND: return "Invalid command";
        default: return "Unknown error";
    }
}