# Multi-Device Deployment Fix

## Issue
Client receives wrong Storage Server IP (`10.2.128.202` instead of `10.2.140.226`) when trying to WRITE.

## Root Cause
The Name Server may be storing incorrect Storage Server IP during registration, or there may be stale data from previous runs.

## Fix Applied
1. **Enhanced IP Detection**: Name Server now uses connection IP (`getpeername()`) if Storage Server reports localhost
2. **Better Logging**: Added detailed logging to track IP storage and retrieval
3. **Validation**: Added checks to ensure Storage Server index is valid before use

## Solution Steps

### Step 1: Restart All Servers (Clear Stale Data)
```bash
# On Device 1 (Name Server)
# Kill any running name_server
pkill name_server
# Remove old metadata
rm -f nm_metadata.dat nm_clients.dat
# Start fresh
./name_server

# On Device 2 (Storage Server)  
# Kill any running storage_server
pkill storage_server
# Start fresh
./storage_server 9001 9002 10.2.128.202

# On Device 3 (Client)
# Just restart client
./client
```

### Step 2: Verify Storage Server Registration
Check Name Server logs:
```bash
# On Device 1
tail -f logs/nm.log | grep "Storage Server registered"
```

Should show:
```
Storage Server registered: IP=10.2.140.226, nm_port=9001, client_port=9002 (connected from 10.2.140.226:xxxxx)
```

### Step 3: Verify File Creation
After CREATE command, check logs:
```bash
# On Device 1
tail -f logs/nm.log | grep "File created"
```

Should show:
```
File created: happy.txt by ooooo (10.2.136.185:xxxxx) on SS0 (IP=10.2.140.226, client_port=9002)
```

### Step 4: Check WRITE Operation
When WRITE is requested, check logs:
```bash
# On Device 1
tail -f logs/nm.log | grep "WRITE.*Sending SS info"
```

Should show:
```
WRITE: Sending SS info to client for file happy.txt: IP=10.2.140.226, port=9002 (ss_idx=0)
```

## If Still Not Working

### Option 1: Use Environment Variable Override
On Storage Server (Device 2):
```bash
export SS_IP=10.2.140.226
./storage_server 9001 9002 10.2.128.202
```

### Option 2: Check Firewall
On Storage Server (Device 2):
```bash
# Linux
sudo ufw allow 9002/tcp
# or
sudo firewall-cmd --add-port=9002/tcp --permanent
sudo firewall-cmd --reload
```

### Option 3: Verify Network Connectivity
From Client (Device 3):
```bash
# Test connection to Storage Server
nc -zv 10.2.140.226 9002
```

## Expected Behavior After Fix

1. **CREATE**: Should show "✓ File Created Successfully!" (not log message)
2. **WRITE**: Should connect to Storage Server IP (`10.2.140.226:9002`), not Name Server IP
3. **Logs**: Should show correct IP addresses in all log messages

## Debugging Commands

```bash
# Check what IPs are stored in Name Server metadata
strings nm_metadata.dat | grep -E "10\.2\.[0-9]+\.[0-9]+"

# Check Storage Server registration
grep "Storage Server registered" logs/nm.log

# Check file-to-SS mapping
grep "File created.*on SS" logs/nm.log
```
