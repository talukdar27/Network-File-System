#!/bin/bash

# Diagnostic script to troubleshoot Name Server connection issues
# Usage: ./diagnose_connection.sh [NM_IP] [NM_PORT]

NM_IP=${1:-${NM_IP:-10.2.136.185}}
NM_PORT=${2:-${NM_PORT:-8080}}

echo "=========================================="
echo "Name Server Connection Diagnostics"
echo "=========================================="
echo ""
echo "Target: $NM_IP:$NM_PORT"
echo ""

# Test 1: Ping test
echo "Test 1: Network Connectivity (Ping)"
echo "--------------------------------------"
if ping -c 2 -W 2 $NM_IP &> /dev/null 2>&1; then
    echo "✓ Host $NM_IP is reachable"
else
    echo "❌ Cannot reach $NM_IP"
    echo "   - Check if devices are on the same network"
    echo "   - Verify IP address is correct"
    echo "   - Check network cables/WiFi connection"
    exit 1
fi
echo ""

# Test 2: Port connectivity
echo "Test 2: Port Connectivity"
echo "--------------------------------------"
if command -v nc &> /dev/null; then
    if nc -zv -w 3 $NM_IP $NM_PORT 2>&1 | grep -q "succeeded\|open"; then
        echo "✓ Port $NM_PORT is open and accepting connections"
    else
        echo "❌ Port $NM_PORT is not accessible"
        echo "   Possible issues:"
        echo "   - Name Server is not running"
        echo "   - Name Server is not listening on $NM_IP"
        echo "   - Firewall is blocking port $NM_PORT"
    fi
elif command -v telnet &> /dev/null; then
    timeout 3 telnet $NM_IP $NM_PORT 2>&1 | grep -q "Connected" && echo "✓ Port is accessible" || echo "❌ Port is not accessible"
else
    echo "⚠️  nc or telnet not available, skipping port test"
fi
echo ""

# Test 3: Check local network interface
echo "Test 3: Local Network Configuration"
echo "--------------------------------------"
if command -v ifconfig &> /dev/null; then
    echo "Your IP addresses:"
    ifconfig | grep "inet " | grep -v "127.0.0.1" | awk '{print "  - " $2}'
elif command -v ip &> /dev/null; then
    echo "Your IP addresses:"
    ip addr show | grep "inet " | grep -v "127.0.0.1" | awk '{print "  - " $2}' | cut -d'/' -f1
else
    echo "⚠️  Cannot determine local IP addresses"
fi
echo ""

# Test 4: Firewall check (Linux)
echo "Test 4: Firewall Status (Linux)"
echo "--------------------------------------"
if command -v ufw &> /dev/null; then
    echo "UFW Status:"
    sudo ufw status | head -5
    echo ""
    echo "To allow port $NM_PORT: sudo ufw allow $NM_PORT/tcp"
elif command -v firewall-cmd &> /dev/null; then
    echo "Firewalld Status:"
    sudo firewall-cmd --list-all 2>/dev/null | head -10
elif command -v iptables &> /dev/null; then
    echo "Checking iptables rules for port $NM_PORT..."
    sudo iptables -L -n | grep $NM_PORT || echo "  No specific rules found for port $NM_PORT"
else
    echo "⚠️  No common firewall tool detected"
fi
echo ""

# Test 5: DNS resolution (if applicable)
echo "Test 5: DNS Resolution"
echo "--------------------------------------"
if [[ $NM_IP =~ ^[0-9]+\.[0-9]+\.[0-9]+\.[0-9]+$ ]]; then
    echo "✓ $NM_IP is a valid IP address (not a hostname)"
else
    echo "Resolving $NM_IP..."
    if host $NM_IP &> /dev/null; then
        host $NM_IP | head -3
    else
        echo "⚠️  Could not resolve $NM_IP"
    fi
fi
echo ""

# Summary and recommendations
echo "=========================================="
echo "Recommendations"
echo "=========================================="
echo ""
echo "On the Name Server machine ($NM_IP), verify:"
echo "  1. Name Server is running:"
echo "     ps aux | grep name_server"
echo ""
echo "  2. Name Server is listening on port $NM_PORT:"
echo "     lsof -i :$NM_PORT"
echo "     or"
echo "     netstat -an | grep $NM_PORT"
echo ""
echo "  3. Name Server is listening on all interfaces (0.0.0.0):"
echo "     netstat -an | grep ':$NM_PORT.*LISTEN'"
echo ""
echo "  4. Firewall allows port $NM_PORT:"
echo "     (Check firewall settings on that machine)"
echo ""
echo "To start Name Server:"
echo "  cd /path/to/course-project-takeiteasy"
echo "  ./name_server"
echo ""
echo "To test connection manually:"
echo "  nc -zv $NM_IP $NM_PORT"
echo "  or"
echo "  telnet $NM_IP $NM_PORT"
echo ""

