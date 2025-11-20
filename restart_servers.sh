#!/bin/bash

# Script to restart servers and ensure logs are created

echo "Stopping existing servers..."
pkill name_server
pkill storage_server

# Wait a moment for processes to stop
sleep 1

echo "Creating logs directory..."
mkdir -p logs

echo "Starting Name Server..."
./name_server > logs/nm_console.log 2>&1 &
NM_PID=$!
sleep 1

if ps -p $NM_PID > /dev/null; then
    echo "✓ Name Server started (PID: $NM_PID)"
else
    echo "❌ Name Server failed to start"
    cat logs/nm_console.log
    exit 1
fi

echo "Starting Storage Server..."
NM_IP=${NM_IP:-10.2.128.202}
./storage_server 9001 9002 $NM_IP > logs/ss_console.log 2>&1 &
SS_PID=$!
sleep 2

if ps -p $SS_PID > /dev/null; then
    echo "✓ Storage Server started (PID: $SS_PID)"
else
    echo "❌ Storage Server failed to start"
    cat logs/ss_console.log
    exit 1
fi

echo ""
echo "=== Log Files ==="
sleep 1
if [ -f "logs/nm.log" ]; then
    echo "✓ logs/nm.log created"
else
    echo "⚠️  logs/nm.log not yet created (will be created on first log entry)"
fi

if [ -f "logs/ss.log" ]; then
    echo "✓ logs/ss.log created"
else
    echo "⚠️  logs/ss.log not yet created (will be created on first log entry)"
fi

echo ""
echo "Servers are running. View logs with:"
echo "  ./view_logs.sh"
echo "  tail -f logs/nm.log"
echo "  tail -f logs/ss.log"

