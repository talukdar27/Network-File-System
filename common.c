
#include "common.h"
#include <stdarg.h>
#include <stdio.h>
#include <time.h>

void get_timestamp(char *buffer, size_t size) {
    time_t now = time(NULL);
    struct tm *tm_info = localtime(&now);
    strftime(buffer, size, "%Y-%m-%d %H:%M:%S", tm_info);
}

void log_message(const char *component, const char *format, ...) {
    char timestamp[64];
    get_timestamp(timestamp, sizeof(timestamp));

    printf("[%s][%s] ", timestamp, component);

    va_list args;
    va_start(args, format);
    vprintf(format, args);
    va_end(args);

    printf("\n");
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