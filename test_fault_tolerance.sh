#!/bin/bash

# Fault Tolerance Testing Script
# This script tests replication, failure detection, and recovery

TEST_DIR="/Users/harshikaaagrawal/course-project-takeiteasy"
CLIENT="$TEST_DIR/client"
NM_LOG="$TEST_DIR/logs/nm.log"
SS_LOG="$TEST_DIR/logs/ss.log"

# Colors for output
GREEN='\033[0;32m'
RED='\033[0;31m'
YELLOW='\033[1;33m'
BLUE='\033[0;34m'
NC='\033[0m' # No Color

test_count=0
pass_count=0
fail_count=0

log_test() {
    echo -e "${BLUE}========================================${NC}"
    echo -e "${YELLOW}[TEST $test_count]${NC} $1"
    echo -e "${BLUE}========================================${NC}"
    test_count=$((test_count + 1))
}

log_pass() {
    echo -e "${GREEN}✓ PASS${NC}: $1"
    pass_count=$((pass_count + 1))
}

log_fail() {
    echo -e "${RED}✗ FAIL${NC}: $1"
    fail_count=$((fail_count + 1))
}

check_log() {
    local pattern="$1"
    local file="$2"
    if grep -q "$pattern" "$file" 2>/dev/null; then
        return 0
    else
        return 1
    fi
}

wait_for_replication() {
    echo "Waiting 3 seconds for replication..."
    sleep 3
}

# Create test input files for client
create_client_input() {
    local input_file="$1"
    shift
    echo "$@" > "$input_file"
}

echo "=========================================="
echo "Fault Tolerance Testing Suite"
echo "=========================================="
echo ""

cd "$TEST_DIR"

# Clean up old test files
rm -f /tmp/test*.txt /tmp/client_input*.txt

# Test 1: Basic File Creation and Replication
log_test "Test 1: Basic File Creation and Replication"

create_client_input /tmp/client_input1.txt "alice" "CREATE test_replication.txt" "EXIT"
cat /tmp/client_input1.txt | timeout 10 $CLIENT > /tmp/test1_output.txt 2>&1

wait_for_replication

# Check if file exists in storage directories
if [ -f "storage/storage/test_replication.txt" ]; then
    log_pass "File exists on primary storage"
    
    # Check replication log
    if check_log "File replicated.*test_replication.txt" "$NM_LOG"; then
        log_pass "Replication logged in NM"
    else
        # Check if replication happened asynchronously
        sleep 2
        if check_log "File replicated.*test_replication.txt" "$NM_LOG"; then
            log_pass "Replication logged in NM (delayed)"
        else
            log_fail "Replication not logged in NM"
            echo "Checking NM log for replication messages..."
            tail -20 "$NM_LOG" | grep -i "replicat" || echo "No replication messages found"
        fi
    fi
else
    log_fail "File missing on primary storage"
    echo "Storage directory contents:"
    ls -la storage/storage/ 2>/dev/null || echo "Storage directory not found"
fi

echo ""

# Test 2: Write Operation Replication
log_test "Test 2: Write Operation Replication"

create_client_input /tmp/client_input2.txt "alice" "WRITE test_replication.txt 0" "0 Hello" "1 World" "2 !" "ETIRW" "EXIT"
cat /tmp/client_input2.txt | timeout 15 $CLIENT > /tmp/test2_output.txt 2>&1

wait_for_replication

if [ -f "storage/storage/test_replication.txt" ]; then
    file_content=$(cat storage/storage/test_replication.txt 2>/dev/null)
    if echo "$file_content" | grep -q "Hello"; then
        log_pass "File content written correctly"
        
        # Check replication happened
        if check_log "File replicated.*test_replication.txt" "$NM_LOG"; then
            log_pass "Write replication logged"
        else
            log_fail "Write replication not logged"
        fi
    else
        log_fail "File content incorrect: $file_content"
    fi
else
    log_fail "File missing after write"
fi

echo ""

# Test 3: Failure Detection
log_test "Test 3: Failure Detection (Killing SS1)"

SS1_PID=$(ps aux | grep "storage_server.*8081" | grep -v grep | awk '{print $2}')
if [ -n "$SS1_PID" ]; then
    echo "Found SS1 with PID: $SS1_PID"
    kill $SS1_PID 2>/dev/null
    echo "Killed SS1. Waiting 20 seconds for failure detection..."
    sleep 20
    
    if check_log "marked as DOWN" "$NM_LOG"; then
        log_pass "NM detected SS1 failure"
        echo "Failure detection log:"
        grep "marked as DOWN" "$NM_LOG" | tail -1
    else
        log_fail "NM did not detect SS1 failure"
        echo "Recent NM logs:"
        tail -10 "$NM_LOG"
    fi
else
    log_fail "Could not find SS1 process"
    echo "Running processes:"
    ps aux | grep storage_server | grep -v grep
fi

echo ""

# Test 4: Read from Replica
log_test "Test 4: Read from Replica (Primary SS Down)"

create_client_input /tmp/client_input4.txt "alice" "READ test_replication.txt" "EXIT"
cat /tmp/client_input4.txt | timeout 10 $CLIENT > /tmp/test4_output.txt 2>&1

if check_log "Using replica SS.*test_replication.txt" "$NM_LOG"; then
    log_pass "NM redirected to replica SS"
    grep "Using replica SS" "$NM_LOG" | tail -1
else
    log_fail "NM did not redirect to replica"
    echo "Recent NM logs:"
    tail -15 "$NM_LOG" | grep -E "(READ|replica|SS)"
fi

if grep -q "Hello" /tmp/test4_output.txt 2>&1; then
    log_pass "Successfully read from replica"
    echo "Read content:"
    grep -A 5 "Reading file" /tmp/test4_output.txt | tail -3
else
    log_fail "Failed to read from replica"
    echo "Client output:"
    cat /tmp/test4_output.txt
fi

echo ""

# Test 5: Write to Replica
log_test "Test 5: Write to Replica (Primary SS Down)"

create_client_input /tmp/client_input5.txt "alice" "WRITE test_replication.txt 1" "0 NewContent" "1 Added" "ETIRW" "EXIT"
cat /tmp/client_input5.txt | timeout 15 $CLIENT > /tmp/test5_output.txt 2>&1

wait_for_replication

if [ -f "storage/storage/test_replication.txt" ]; then
    file_content=$(cat storage/storage/test_replication.txt 2>/dev/null)
    if echo "$file_content" | grep -q "NewContent"; then
        log_pass "Successfully wrote to replica"
        echo "File content: $file_content"
    else
        log_fail "Write to replica may have failed"
        echo "File content: $file_content"
    fi
else
    log_fail "File missing on replica after write"
fi

echo ""

# Test 6: SS Recovery
log_test "Test 6: SS Recovery"

echo "Restarting SS1..."
cd "$TEST_DIR"
./storage_server 8081 9001 127.0.0.1 > /dev/null 2>&1 &
sleep 12

if check_log "recovered\|Storage Server.*registered" "$NM_LOG"; then
    log_pass "NM detected SS1 recovery/registration"
    grep -E "recovered|registered" "$NM_LOG" | tail -2
else
    log_fail "NM did not detect SS1 recovery"
    echo "Recent NM logs:"
    tail -10 "$NM_LOG"
fi

SS1_PID=$(ps aux | grep "storage_server.*8081" | grep -v grep | awk '{print $2}')
if [ -n "$SS1_PID" ]; then
    log_pass "SS1 is running again (PID: $SS1_PID)"
else
    log_fail "SS1 did not restart"
fi

echo ""

# Test 7: File Synchronization After Recovery
log_test "Test 7: File Synchronization After Recovery"

sleep 5

if [ -f "storage/storage/test_replication.txt" ]; then
    log_pass "File exists on recovered SS1"
    
    # Check if SS1 reported files during registration
    if check_log "Reported.*existing files\|Scanning storage directory" "$SS_LOG"; then
        log_pass "SS1 reported existing files during recovery"
        grep -E "Reported|Scanning" "$SS_LOG" | tail -2
    else
        log_fail "SS1 did not report existing files"
        echo "SS logs:"
        tail -20 "$SS_LOG" | grep -E "Reported|Scanning|existing"
    fi
else
    log_fail "File missing on recovered SS1"
    echo "Storage directory contents:"
    ls -la storage/storage/ 2>/dev/null
fi

echo ""

# Test 8: Multiple Files Replication
log_test "Test 8: Multiple Files Replication"

create_client_input /tmp/client_input8.txt "alice" "CREATE file1.txt" "CREATE file2.txt" "CREATE file3.txt" "WRITE file1.txt 0" "0 Content1" "ETIRW" "WRITE file2.txt 0" "0 Content2" "ETIRW" "WRITE file3.txt 0" "0 Content3" "ETIRW" "EXIT"
cat /tmp/client_input8.txt | timeout 20 $CLIENT > /tmp/test8_output.txt 2>&1

wait_for_replication

files_replicated=0
for file in file1.txt file2.txt file3.txt; do
    if [ -f "storage/storage/$file" ]; then
        files_replicated=$((files_replicated + 1))
    fi
done

if [ $files_replicated -eq 3 ]; then
    log_pass "All 3 files created successfully"
    
    # Check replication logs
    replication_count=$(grep -c "File replicated" "$NM_LOG" 2>/dev/null || echo "0")
    if [ "$replication_count" -gt 0 ]; then
        log_pass "Replication logged for files ($replication_count instances)"
    else
        log_fail "No replication logs found"
    fi
else
    log_fail "Only $files_replicated/3 files created"
    echo "Files in storage:"
    ls -1 storage/storage/*.txt 2>/dev/null | xargs -n1 basename
fi

echo ""

# Test 9: Folder Replication
log_test "Test 9: Folder Replication"

create_client_input /tmp/client_input9.txt "alice" "CREATEFOLDER test_folder" "CREATE test_folder/folder_file.txt" "WRITE test_folder/folder_file.txt 0" "0 FolderContent" "ETIRW" "EXIT"
cat /tmp/client_input9.txt | timeout 15 $CLIENT > /tmp/test9_output.txt 2>&1

wait_for_replication

if [ -f "storage/storage/test_folder/folder_file.txt" ]; then
    file_content=$(cat storage/storage/test_folder/folder_file.txt 2>/dev/null)
    if echo "$file_content" | grep -q "FolderContent"; then
        log_pass "Folder file created and written correctly"
    else
        log_fail "Folder file content incorrect: $file_content"
    fi
else
    log_fail "Folder file missing"
    echo "Storage directory structure:"
    find storage/storage -type f 2>/dev/null | head -10
fi

echo ""

# Summary
echo "=========================================="
echo "Test Summary"
echo "=========================================="
echo "Total Tests: $test_count"
echo -e "${GREEN}Passed: $pass_count${NC}"
echo -e "${RED}Failed: $fail_count${NC}"
echo ""

# Show key log excerpts
echo "=========================================="
echo "Key Log Excerpts"
echo "=========================================="
echo ""
echo "Replication logs:"
grep -i "replicated" "$NM_LOG" 2>/dev/null | tail -5 || echo "No replication logs found"
echo ""
echo "Failure detection logs:"
grep -i "DOWN\|recovered" "$NM_LOG" 2>/dev/null | tail -5 || echo "No failure/recovery logs found"
echo ""

if [ $fail_count -eq 0 ]; then
    echo -e "${GREEN}All tests passed!${NC}"
    exit 0
else
    echo -e "${RED}Some tests failed. Check logs for details.${NC}"
    echo "Full logs available at:"
    echo "  NM: $NM_LOG"
    echo "  SS: $SS_LOG"
    exit 1
fi
