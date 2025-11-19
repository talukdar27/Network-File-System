#!/bin/bash

# Color codes for output
GREEN='\033[0;32m'
BLUE='\033[0;34m'
YELLOW='\033[1;33m'
RED='\033[0;31m'
NC='\033[0m' # No Color

# Function to print section headers
print_section() {
    echo -e "\n${BLUE}========================================${NC}"
    echo -e "${BLUE}$1${NC}"
    echo -e "${BLUE}========================================${NC}\n"
}

# Function to print test step
print_step() {
    echo -e "${YELLOW}>>> $1${NC}"
}

# Function to print success
print_success() {
    echo -e "${GREEN}✓ $1${NC}"
}

# Function to print error
print_error() {
    echo -e "${RED}✗ $1${NC}"
}

# Cleanup function
cleanup() {
    print_section "CLEANING UP"

    # Kill all processes
    pkill -f "./name_server" 2>/dev/null
    pkill -f "./storage_server" 2>/dev/null
    pkill -f "./client" 2>/dev/null

    # Wait for processes to terminate
    sleep 2

    # Clean up files
    make clean > /dev/null 2>&1

    print_success "Cleanup complete"
}

# Trap to cleanup on script exit
trap cleanup EXIT INT TERM

# Start fresh
print_section "INITIAL SETUP"
make clean > /dev/null 2>&1
make

if [ $? -ne 0 ]; then
    print_error "Compilation failed!"
    exit 1
fi

print_success "Compilation successful"

# Start Name Server
print_step "Starting Name Server..."
./name_server > /tmp/nm.log 2>&1 &
NM_PID=$!
sleep 3

if ! kill -0 $NM_PID 2>/dev/null; then
    print_error "Name Server failed to start"
    echo "Name Server logs:"
    cat /tmp/nm.log
    exit 1
fi
print_success "Name Server started (PID: $NM_PID)"

# Start Storage Server 1
print_step "Starting Storage Server 1..."
./storage_server 9001 9002 127.0.0.1 > /tmp/ss1.log 2>&1 &
SS1_PID=$!
sleep 3

if ! kill -0 $SS1_PID 2>/dev/null; then
    print_error "Storage Server 1 failed to start"
    echo "Storage Server 1 logs:"
    cat /tmp/ss1.log
    echo "Name Server logs:"
    tail -20 /tmp/nm.log
    exit 1
fi
print_success "Storage Server 1 started (PID: $SS1_PID)"

# Start Storage Server 2
print_step "Starting Storage Server 2..."
./storage_server 9003 9004 127.0.0.1 > /tmp/ss2.log 2>&1 &
SS2_PID=$!
sleep 3

if ! kill -0 $SS2_PID 2>/dev/null; then
    print_error "Storage Server 2 failed to start"
    echo "Storage Server 2 logs:"
    cat /tmp/ss2.log
    exit 1
fi
print_success "Storage Server 2 started (PID: $SS2_PID)"

# Give servers time to register with each other
sleep 2

# ============================================
# TEST 1: BASIC CONNECTIVITY
# ============================================

print_section "TEST 1: BASIC CONNECTIVITY"

print_step "Testing client connection..."

{
    echo "alice"
    sleep 1
    echo "LIST"
    sleep 1
    echo "EXIT"
} | timeout 10 ./client > /tmp/client_test.log 2>&1

if [ $? -eq 0 ]; then
    print_success "Client connectivity test passed"
else
    print_error "Client connectivity test failed"
    echo "Client logs:"
    cat /tmp/client_test.log
    exit 1
fi

# ============================================
# TEST 2: HIERARCHICAL FOLDER STRUCTURE
# ============================================

print_section "TEST 2: HIERARCHICAL FOLDER STRUCTURE"

print_step "Testing with Alice (Client 1)..."

{
    echo "alice"
    sleep 1

    echo "CREATEFOLDER documents"
    sleep 1

    echo "CREATE documents/file1.txt"
    sleep 1

    echo "WRITE documents/file1.txt 0"
    sleep 1
    echo "0 This is a report."
    sleep 1
    echo "ETIRW"
    sleep 2

    echo "READ documents/file1.txt"
    sleep 1

    echo "VIEW -a"
    sleep 1

    echo "EXIT"
} | timeout 60 ./client

print_success "Test 2 completed"

# ============================================
# TEST 3: ACCESS REQUESTS
# ============================================

print_section "TEST 3: ACCESS REQUESTS"

print_step "Alice creates files..."

{
    echo "alice"
    sleep 1

    echo "CREATE privatefile.txt"
    sleep 1

    echo "WRITE privatefile.txt 0"
    sleep 1
    echo "0 Alice's private content."
    sleep 1
    echo "ETIRW"
    sleep 2

    echo "EXIT"
} | timeout 30 ./client &
wait $!

sleep 2

print_step "Bob requests access..."

{
    echo "bob"
    sleep 1

    echo "REQUESTACCESS -R privatefile.txt"
    sleep 1

    echo "EXIT"
} | timeout 30 ./client &
wait $!

sleep 2

print_step "Alice approves request..."

{
    echo "alice"
    sleep 1

    echo "LISTREQUESTS"
    sleep 1

    echo "APPROVEREQUEST privatefile.txt bob"
    sleep 1

    echo "EXIT"
} | timeout 30 ./client &
wait $!

sleep 2

print_step "Bob can now read..."

{
    echo "bob"
    sleep 1

    echo "READ privatefile.txt"
    sleep 1

    echo "EXIT"
} | timeout 30 ./client

print_success "Test 3 completed"

# ============================================
# FINAL SUMMARY
# ============================================

print_section "TEST SUMMARY"

echo "Checking log files..."
if [ -f logs/nm.log ]; then
    echo -e "${GREEN}✓ Name Server log exists${NC}"
    echo "  Last 5 entries:"
    tail -5 logs/nm.log | sed 's/^/    /'
fi

if [ -f logs/ss.log ]; then
    echo -e "${GREEN}✓ Storage Server log exists${NC}"
    echo "  Last 5 entries:"
    tail -5 logs/ss.log | sed 's/^/    /'
fi

echo ""
echo "Checking metadata files..."
if [ -f nm_metadata.dat ]; then
    print_success "Metadata file exists"
fi

if [ -f nm_clients.dat ]; then
    print_success "Client registry exists"
fi

echo ""
echo "Checking storage structure..."
if [ -d storage ]; then
    echo -e "${GREEN}✓ Storage directory exists${NC}"
    echo "  Contents:"
    find storage -type f 2>/dev/null | head -10 | sed 's/^/    /'
fi

print_section "ALL TESTS COMPLETED SUCCESSFULLY"

echo "Test script completed. Processes will be cleaned up automatically."

# Keep script running briefly to show results
sleep 2
