# Starting Servers - Quick Guide

## On the Name Server Machine (IP: 10.2.136.185)

### 1. Start the Name Server
```bash
cd /path/to/course-project-takeiteasy
./name_server
```

You should see:
```
Starting Name Server on port 8080...
```

### 2. Verify Name Server is Running
```bash
# Check if process is running
ps aux | grep name_server

# Check if port 8080 is listening
lsof -i :8080
# or
netstat -an | grep 8080
```

### 3. Verify Listening on All Interfaces
The Name Server should be listening on `0.0.0.0:8080` (all interfaces), not just `127.0.0.1:8080`.

Check with:
```bash
netstat -an | grep 8080
# Should show: 0.0.0.0:8080 or :::8080
```

### 4. Check Firewall
On Linux:
```bash
# Check UFW status
sudo ufw status

# Allow port 8080 if needed
sudo ufw allow 8080/tcp

# Check firewalld
sudo firewall-cmd --list-all
sudo firewall-cmd --add-port=8080/tcp --permanent
sudo firewall-cmd --reload
```

On macOS:
- System Settings → Network → Firewall → Options
- Make sure the firewall allows incoming connections on port 8080

## On the Client Machine

### 1. Set Environment Variables
```bash
export NM_IP=10.2.136.185
export NM_PORT=8080  # Optional, defaults to 8080
```

### 2. Test Connection
```bash
# Test connectivity
nc -zv 10.2.136.185 8080
# or
telnet 10.2.136.185 8080
```

### 3. Run Client
```bash
./client
```

## Troubleshooting "Connection Refused"

"Connection refused" means:
- ❌ Name Server is NOT running
- ❌ Name Server is running but NOT listening on the correct IP/port
- ❌ Firewall is blocking the connection

### Steps to Fix:

1. **On Name Server machine**, verify:
   ```bash
   # Is it running?
   ps aux | grep name_server
   
   # Is port 8080 listening?
   lsof -i :8080
   
   # Is it listening on all interfaces?
   netstat -an | grep 8080
   # Should show: 0.0.0.0:8080 (not 127.0.0.1:8080)
   ```

2. **If Name Server is not running**, start it:
   ```bash
   ./name_server
   ```

3. **If port is not listening**, check:
   - Is another process using port 8080?
   - Check logs: `cat logs/nm.log`

4. **If firewall is blocking**, allow port 8080:
   ```bash
   # Linux (UFW)
   sudo ufw allow 8080/tcp
   
   # Linux (firewalld)
   sudo firewall-cmd --add-port=8080/tcp --permanent
   sudo firewall-cmd --reload
   ```

5. **Verify network connectivity**:
   ```bash
   # From client machine
   ping 10.2.136.185
   
   # Test port
   nc -zv 10.2.136.185 8080
   ```

## Quick Diagnostic Script

Run the diagnostic script on the client machine:
```bash
./diagnose_connection.sh 10.2.136.185 8080
```

This will check:
- Network connectivity
- Port accessibility
- Local network configuration
- Firewall status

