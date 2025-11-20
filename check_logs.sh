#!/bin/bash

# Quick script to check log status

echo "=== Log Status Check ==="
echo ""

# Check if logs directory exists
if [ -d "logs" ]; then
    echo "✓ logs/ directory exists"
else
    echo "❌ logs/ directory does NOT exist"
    echo "   Creating it now..."
    mkdir -p logs
fi

echo ""

# Check for log files
if [ -f "logs/nm.log" ]; then
    SIZE=$(ls -lh logs/nm.log | awk '{print $5}')
    LINES=$(wc -l < logs/nm.log)
    echo "✓ logs/nm.log exists ($SIZE, $LINES lines)"
    echo "   Last 3 lines:"
    tail -3 logs/nm.log | sed 's/^/   /'
else
    echo "❌ logs/nm.log does NOT exist"
fi

echo ""

if [ -f "logs/ss.log" ]; then
    SIZE=$(ls -lh logs/ss.log | awk '{print $5}')
    LINES=$(wc -l < logs/ss.log)
    echo "✓ logs/ss.log exists ($SIZE, $LINES lines)"
    echo "   Last 3 lines:"
    tail -3 logs/ss.log | sed 's/^/   /'
else
    echo "❌ logs/ss.log does NOT exist"
fi

echo ""
echo "=== Server Status ==="

if pgrep -x name_server > /dev/null; then
    PID=$(pgrep -x name_server | head -1)
    echo "✓ Name Server is running (PID: $PID)"
else
    echo "❌ Name Server is NOT running"
fi

if pgrep -f storage_server > /dev/null; then
    PID=$(pgrep -f storage_server | head -1)
    echo "✓ Storage Server is running (PID: $PID)"
else
    echo "❌ Storage Server is NOT running"
fi

echo ""
echo "=== Recommendations ==="

if [ ! -f "logs/nm.log" ] || [ ! -f "logs/ss.log" ]; then
    echo "⚠️  Log files are missing. Try:"
    echo "   1. Restart the servers:"
    echo "      pkill name_server storage_server"
    echo "      ./name_server &"
    echo "      ./storage_server 9001 9002 10.2.128.202 &"
    echo ""
    echo "   2. Or check terminal output - logs are also printed there"
fi

