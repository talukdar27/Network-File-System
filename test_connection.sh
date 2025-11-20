#!/bin/bash

# Test script to check if Name Server is accessible
# Usage: ./test_connection.sh <NM_IP>

NM_IP=${1:-10.2.136.185}
NM_PORT=8080

echo "Testing connection to Name Server at $NM_IP:$NM_PORT..."

# Test 1: Check if port is open
if command -v nc &> /dev/null; then
    echo "Test 1: Checking if port $NM_PORT is open..."
    if nc -zv -w 3 $NM_IP $NM_PORT 2>&1 | grep -q "succeeded"; then
        echo "✓ Port $NM_PORT is open and accessible"
    else
        echo "❌ Port $NM_PORT is not accessible"
        echo "   Possible issues:"
        echo "   - Name Server is not running"
        echo "   - Firewall is blocking the port"
        echo "   - Wrong IP address"
        exit 1
    fi
elif command -v telnet &> /dev/null; then
    echo "Test 1: Checking if port $NM_PORT is open..."
    timeout 3 telnet $NM_IP $NM_PORT 2>&1 | grep -q "Connected" && echo "✓ Port is accessible" || echo "❌ Port is not accessible"
else
    echo "⚠️  nc or telnet not available, skipping port test"
fi

# Test 2: Ping test
echo ""
echo "Test 2: Checking network connectivity..."
if ping -c 2 -W 2 $NM_IP &> /dev/null; then
    echo "✓ Network connectivity OK"
else
    echo "❌ Cannot reach $NM_IP"
    echo "   Possible issues:"
    echo "   - Devices are not on the same network"
    echo "   - Wrong IP address"
    exit 1
fi

echo ""
echo "✓ All tests passed! Name Server should be accessible."
echo "   Try running: export NM_IP=$NM_IP && ./client"

