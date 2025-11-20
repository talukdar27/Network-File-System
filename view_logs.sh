#!/bin/bash

# Script to view logs from Name Server and Storage Server
# Usage: ./view_logs.sh [nm|ss|all] [tail|cat|follow]

LOG_TYPE=${1:-all}
VIEW_MODE=${2:-tail}

NM_LOG="logs/nm.log"
SS_LOG="logs/ss.log"

# Create logs directory if it doesn't exist
mkdir -p logs

case $LOG_TYPE in
    nm|NM)
        if [ -f "$NM_LOG" ]; then
            case $VIEW_MODE in
                tail)
                    echo "=== Name Server Logs (last 50 lines) ==="
                    tail -50 "$NM_LOG"
                    ;;
                cat)
                    echo "=== Name Server Logs (full) ==="
                    cat "$NM_LOG"
                    ;;
                follow|f)
                    echo "=== Following Name Server Logs (Ctrl+C to exit) ==="
                    tail -f "$NM_LOG"
                    ;;
                *)
                    echo "Usage: $0 [nm|ss|all] [tail|cat|follow]"
                    exit 1
                    ;;
            esac
        else
            echo "❌ Log file not found: $NM_LOG"
            echo "   Make sure the Name Server is running"
        fi
        ;;
    ss|SS)
        if [ -f "$SS_LOG" ]; then
            case $VIEW_MODE in
                tail)
                    echo "=== Storage Server Logs (last 50 lines) ==="
                    tail -50 "$SS_LOG"
                    ;;
                cat)
                    echo "=== Storage Server Logs (full) ==="
                    cat "$SS_LOG"
                    ;;
                follow|f)
                    echo "=== Following Storage Server Logs (Ctrl+C to exit) ==="
                    tail -f "$SS_LOG"
                    ;;
                *)
                    echo "Usage: $0 [nm|ss|all] [tail|cat|follow]"
                    exit 1
                    ;;
            esac
        else
            echo "❌ Log file not found: $SS_LOG"
            echo "   Make sure the Storage Server is running"
        fi
        ;;
    all|*)
        echo "=== Name Server Logs ==="
        if [ -f "$NM_LOG" ]; then
            tail -20 "$NM_LOG"
        else
            echo "❌ Log file not found: $NM_LOG"
        fi
        echo ""
        echo "=== Storage Server Logs ==="
        if [ -f "$SS_LOG" ]; then
            tail -20 "$SS_LOG"
        else
            echo "❌ Log file not found: $SS_LOG"
        fi
        ;;
esac

