#!/bin/bash

echo "=== Cleaning and Restarting Name Server ==="
echo ""

# Kill existing Name Server
echo "1. Killing existing Name Server..."
pkill name_server
sleep 1

# Remove old metadata (optional - comment out if you want to keep file metadata)
echo "2. Removing old metadata files..."
rm -f nm_metadata.dat nm_clients.dat nm_requests.dat

echo "3. Name Server metadata cleared."
echo ""
echo "Now restart the Name Server:"
echo "  ./name_server"
echo ""
echo "Then restart the Storage Server on Device 2:"
echo "  ./storage_server 9001 9002 10.2.128.202"
echo ""
echo "Check Name Server logs to verify correct IP:"
echo "  tail -f logs/nm.log | grep 'Storage Server registered'"

