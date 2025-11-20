# Logging Guide

## Where Are Logs?





Logs are stored in the `logs/` directory:
- **Name Server logs**: `logs/nm.log`
- **Storage Server logs**: `logs/ss.log`

## Why Can't I See Logs?

### Issue 1: Logs Directory Doesn't Exist
The `logs/` directory is created automatically when servers start, but if servers were started before the directory existed, logs won't be created.

**Solution**: Restart the servers
```bash
# Kill existing servers
pkill name_server
pkill storage_server

# Create logs directory manually (optional)
mkdir -p logs

# Start servers again
./name_server &
./storage_server 9001 9002 10.2.128.202 &
```

### Issue 2: Servers Not Running
If servers aren't running, no logs will be generated.

**Check if servers are running**:
```bash
ps aux | grep -E "(name_server|storage_server)" | grep -v grep
```

### Issue 3: Logs Are Being Written But You're Looking in Wrong Place
Logs are written to `logs/nm.log` and `logs/ss.log` in the **current working directory** where the server was started.

**Find where servers are running**:
```bash
# Find the working directory of running servers
lsof -p $(pgrep name_server) | grep cwd
lsof -p $(pgrep storage_server) | grep cwd
```

### Issue 4: Permission Issues
If the logs directory can't be created or written to, logs won't be saved.

**Check permissions**:
```bash
ls -la logs/
# Should show write permissions
```

## How to View Logs

### Method 1: Using the View Script
```bash
# View last 50 lines of all logs
./view_logs.sh

# View Name Server logs only
./view_logs.sh nm

# View Storage Server logs only
./view_logs.sh ss

# Follow logs in real-time
./view_logs.sh nm follow
./view_logs.sh ss follow
```

### Method 2: Direct Commands
```bash
# View Name Server logs
tail -50 logs/nm.log
cat logs/nm.log

# View Storage Server logs
tail -50 logs/ss.log
cat logs/ss.log

# Follow logs in real-time
tail -f logs/nm.log
tail -f logs/ss.log
```

### Method 3: View All Logs
```bash
# View both logs
tail -20 logs/nm.log logs/ss.log

# Or use the script
./view_logs.sh all
```

## Log Format

Each log entry follows this format:
```
[YYYY-MM-DD HH:MM:SS][COMPONENT] Message details
```

Example:
```
[2025-11-20 21:09:45][NM] Name Server started successfully on 0.0.0.0:8080
[2025-11-20 21:09:46][NM] Request from user1 (10.2.128.202:54321): operation=3, file=test.txt
[2025-11-20 21:09:46][SS] File created: test.txt
```

## Logging Behavior

1. **Logs are written to BOTH files AND terminal** - You'll see log messages in the terminal where servers are running
2. **Logs are appended** - New entries are added to the end of the file
3. **Thread-safe** - Multiple threads can write logs safely
4. **Automatic directory creation** - The `logs/` directory is created automatically when servers start

## Troubleshooting

### No Log Files Created
1. Check if servers are running: `ps aux | grep name_server`
2. Check if logs directory exists: `ls -la logs/`
3. Check for permission errors in terminal output
4. Restart servers to recreate logs directory

### Logs Are Empty
- Servers may have just started - wait for operations to occur
- Check terminal output - logs are also printed there
- Verify servers are receiving requests

### Can't Find Logs
- Logs are in the directory where servers were started
- Use `lsof` to find the working directory of running servers
- Check if you're in the right directory: `pwd`

## Quick Commands

```bash
# Create logs directory
mkdir -p logs

# View logs
tail -f logs/nm.log        # Name Server
tail -f logs/ss.log        # Storage Server

# Check if logs exist
ls -lh logs/*.log

# Count log entries
wc -l logs/nm.log logs/ss.log

# Search logs
grep "error" logs/nm.log
grep "CREATE" logs/nm.log
```

