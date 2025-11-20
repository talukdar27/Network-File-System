# Hardcoded Values Analysis

This document lists all hardcoded values found in the codebase and their status.

## ✅ Fixed Issues

### 1. Port 8080 Hardcoded in Storage Server
- **Location**: `storage_server.c:1879`
- **Issue**: Hardcoded `htons(8080)` instead of using constant
- **Fix**: Changed to use `NM_PORT` constant from `common.h`
- **Status**: ✅ Fixed

### 2. NM_PORT Not Configurable in Client
- **Location**: `client.c:10`
- **Issue**: Port was hardcoded and not configurable via environment variable
- **Fix**: Added support for `NM_PORT` environment variable with fallback to default
- **Status**: ✅ Fixed

### 3. Port 8080 Defined in Multiple Places
- **Locations**: `name_server.c:4`, `client.c:10`
- **Issue**: Port defined separately in each file
- **Fix**: Moved `NM_PORT` definition to `common.h` for consistency
- **Status**: ✅ Fixed

## 📝 Documented (Not Critical)

### 4. Port 9999 in Client Registration
- **Location**: `client.c:207`
- **Issue**: Hardcoded port 9999 in client registration message
- **Status**: ✅ Documented - This is a placeholder value. Clients don't actually listen for connections, so this port is never used. The actual connection port is detected by the server via `getpeername()`.

### 5. Default IP Address "127.0.0.1"
- **Location**: `client.c:9`
- **Issue**: Default IP is localhost
- **Status**: ✅ OK - This is a sensible default that can be overridden with `NM_IP` environment variable

### 6. Storage Directory "./storage"
- **Location**: `storage_server.c:3`
- **Issue**: Hardcoded relative path
- **Status**: ✅ OK - Relative path is fine for this use case

### 7. Temporary File Path "/tmp/nfs_exec_*.sh"
- **Location**: `name_server.c:2343`
- **Issue**: Hardcoded `/tmp/` path
- **Status**: ✅ OK - `/tmp/` is standard on Unix-like systems

## 🔧 Configuration Options

### Environment Variables Supported:
- `NM_IP` - Name Server IP address (default: 127.0.0.1)
- `NM_PORT` - Name Server port (default: 8080)

### Usage:
```bash
# Set Name Server IP
export NM_IP=10.2.136.185

# Set Name Server port (optional)
export NM_PORT=8080

# Run client
./client
```

## 📋 Summary

All critical hardcoded values have been fixed:
- ✅ Port 8080 now uses constant from `common.h`
- ✅ Port is configurable via `NM_PORT` environment variable
- ✅ Storage server uses constant instead of hardcoded value
- ✅ All hardcoded values are either fixed or documented as intentional

The codebase is now more flexible and can work across different network configurations without code changes.

