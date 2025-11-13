#!/bin/bash

# Colors for output
RED='\033[0;31m'
GREEN='\033[0;32m'
YELLOW='\033[1;33m'
BLUE='\033[0;34m'
NC='\033[0m' # No Color

# Test counters
TESTS_PASSED=0
TESTS_FAILED=0
TEST_NUM=0

# Function to print test header
print_test() {
    TEST_NUM=$((TEST_NUM + 1))
    echo -e "\n${BLUE}═══════════════════════════════════════════════════════${NC}"
    echo -e "${BLUE}Test $TEST_NUM: $1${NC}"
    echo -e "${BLUE}═══════════════════════════════════════════════════════${NC}"
}

# Function to check test result
check_result() {
    if [ $? -eq 0 ]; then
        echo -e "${GREEN}✓ PASSED${NC}"
        TESTS_PASSED=$((TESTS_PASSED + 1))
    else
        echo -e "${RED}✗ FAILED${NC}"
        TESTS_FAILED=$((TESTS_FAILED + 1))
    fi
}

# Function to send command to client
send_command() {
    echo "$1" | timeout 5 ./client_test_input
}

# Create a test input script
create_test_client() {
    cat > client_test_input <<'EOF'
#!/usr/bin/expect -f
set timeout 10
set username [lindex $argv 0]
set command [lindex $argv 1]

spawn ./client
expect "Enter your username:"
send "$username\r"
expect "Client>"
send "$command\r"
expect "Client>"
send "EXIT\r"
expect eof
EOF
    chmod +x client_test_input
}

# Clean up function
cleanup() {
    echo -e "\n${YELLOW}Cleaning up test environment...${NC}"
    rm -f client_test_input
    rm -f test_*.txt
    rm -rf storage/test_*
    echo -e "${GREEN}Cleanup complete${NC}"
}

# Print banner
echo -e "${BLUE}"
echo "╔════════════════════════════════════════════════════════╗"
echo "║         Network File System - Test Suite              ║"
echo "║                 Comprehensive Tests                    ║"
echo "╚════════════════════════════════════════════════════════╝"
echo -e "${NC}"

# Check if servers are running
echo -e "${YELLOW}Checking if servers are running...${NC}"
if ! pgrep -x "name_server" > /dev/null; then
    echo -e "${RED}Error: Name Server is not running!${NC}"
    echo -e "${YELLOW}Please start the name server first:${NC} ./name_server"
    exit 1
fi

if ! pgrep -x "storage_server" > /dev/null; then
    echo -e "${RED}Error: Storage Server is not running!${NC}"
    echo -e "${YELLOW}Please start a storage server first:${NC} ./storage_server 9001 9002 127.0.0.1"
    exit 1
fi

echo -e "${GREEN}✓ Servers are running${NC}"
sleep 1

# Check if expect is installed
if ! command -v expect &> /dev/null; then
    echo -e "${YELLOW}Installing expect for automated testing...${NC}"
    sudo apt-get install -y expect > /dev/null 2>&1
fi

create_test_client

# ==========================================
# TEST 1: CREATE command
# ==========================================
print_test "CREATE - Creating a new file"
expect client_test_input user1 "CREATE test_create.txt" > /dev/null 2>&1
check_result

# ==========================================
# TEST 2: CREATE - Duplicate file
# ==========================================
print_test "CREATE - Attempting to create duplicate file (should fail)"
expect client_test_input user1 "CREATE test_create.txt" 2>&1 | grep -q "already exists"
check_result

# ==========================================
# TEST 3: VIEW - List files
# ==========================================
print_test "VIEW - Listing all files"
expect client_test_input user1 "VIEW" 2>&1 | grep -q "test_create.txt"
check_result

# ==========================================
# TEST 4: WRITE - Writing to file (sentence 0)
# ==========================================
print_test "WRITE - Writing first sentence"
cat > write_test.exp <<'EOF'
#!/usr/bin/expect -f
set timeout 10
spawn ./client
expect "Enter your username:"
send "user1\r"
expect "Client>"
send "WRITE test_create.txt 0\r"
expect "Client:"
send "0 Hello\r"
expect "Client:"
send "1 World\r"
expect "Client:"
send "2 from\r"
expect "Client:"
send "3 NFS.\r"
expect "Client:"
send "ETIRW\r"
expect "Write Successful"
expect "Client>"
send "EXIT\r"
expect eof
EOF
chmod +x write_test.exp
./write_test.exp > /dev/null 2>&1
check_result
rm -f write_test.exp

# ==========================================
# TEST 5: READ - Reading file content
# ==========================================
print_test "READ - Reading file content"
expect client_test_input user1 "READ test_create.txt" 2>&1 | grep -q "Hello World from NFS."
check_result

# ==========================================
# TEST 6: INFO - Getting file information
# ==========================================
print_test "INFO - Getting file metadata"
OUTPUT=$(expect client_test_input user1 "INFO test_create.txt" 2>&1)
echo "$OUTPUT" | grep -q "File: test_create.txt" && \
echo "$OUTPUT" | grep -q "Owner: user1" && \
echo "$OUTPUT" | grep -q "Size:" && \
echo "$OUTPUT" | grep -q "bytes"
check_result

# ==========================================
# TEST 7: VIEW -l - Detailed view
# ==========================================
print_test "VIEW -l - Detailed file listing"
OUTPUT=$(expect client_test_input user1 "VIEW -l" 2>&1)
echo "$OUTPUT" | grep -q "Filename" && \
echo "$OUTPUT" | grep -q "Words" && \
echo "$OUTPUT" | grep -q "Chars" && \
echo "$OUTPUT" | grep -q "test_create.txt"
check_result

# ==========================================
# TEST 8: WRITE - Multiple sentences
# ==========================================
print_test "WRITE - Writing second sentence"
cat > write_test2.exp <<'EOF'
#!/usr/bin/expect -f
set timeout 10
spawn ./client
expect "Enter your username:"
send "user1\r"
expect "Client>"
send "WRITE test_create.txt 1\r"
expect "Client:"
send "0 This\r"
expect "Client:"
send "1 is\r"
expect "Client:"
send "2 sentence\r"
expect "Client:"
send "3 two!\r"
expect "Client:"
send "ETIRW\r"
expect "Write Successful"
expect "Client>"
send "EXIT\r"
expect eof
EOF
chmod +x write_test2.exp
./write_test2.exp > /dev/null 2>&1
check_result
rm -f write_test2.exp

# ==========================================
# TEST 9: READ - Verify multiple sentences
# ==========================================
print_test "READ - Verifying multiple sentences"
OUTPUT=$(expect client_test_input user1 "READ test_create.txt" 2>&1)
echo "$OUTPUT" | grep -q "Hello World from NFS." && \
echo "$OUTPUT" | grep -q "This is sentence two!"
check_result

# ==========================================
# TEST 10: STREAM - Streaming file content
# ==========================================
print_test "STREAM - Streaming file word by word"
expect client_test_input user1 "STREAM test_create.txt" 2>&1 | grep -q "Hello"
check_result

# ==========================================
# TEST 11: Access Control - Add user
# ==========================================
print_test "LIST - Listing users"
expect client_test_input user1 "LIST" 2>&1 | grep -q "user1"
check_result

# ==========================================
# TEST 12: CREATE file for user2
# ==========================================
print_test "CREATE - Creating file as different user"
expect client_test_input user2 "CREATE test_user2.txt" > /dev/null 2>&1
check_result

# ==========================================
# TEST 13: ADDACCESS - Grant read access
# ==========================================
print_test "ADDACCESS - Granting read access to user2"
expect client_test_input user1 "ADDACCESS -R test_create.txt user2" 2>&1 | grep -q "successfully"
check_result

# ==========================================
# TEST 14: Verify read access
# ==========================================
print_test "READ - User2 reading file with read access"
expect client_test_input user2 "READ test_create.txt" 2>&1 | grep -q "Hello World"
check_result

# ==========================================
# TEST 15: ADDACCESS - Grant write access
# ==========================================
print_test "ADDACCESS - Granting write access to user2"
expect client_test_input user1 "ADDACCESS -W test_create.txt user2" 2>&1 | grep -q "successfully"
check_result

# ==========================================
# TEST 16: UNDO - Undo last write
# ==========================================
print_test "UNDO - Reverting last modification"
expect client_test_input user1 "UNDO test_create.txt" 2>&1 | grep -q "Undo Successful"
check_result

# ==========================================
# TEST 17: READ after UNDO
# ==========================================
print_test "READ - Verifying UNDO worked"
OUTPUT=$(expect client_test_input user1 "READ test_create.txt" 2>&1)
echo "$OUTPUT" | grep -q "Hello World from NFS."
check_result

# ==========================================
# TEST 18: EXEC - Create executable file
# ==========================================
print_test "EXEC - Creating and executing command file"
cat > exec_test.exp <<'EOF'
#!/usr/bin/expect -f
set timeout 10
spawn ./client
expect "Enter your username:"
send "user1\r"
expect "Client>"
send "CREATE test_exec.txt\r"
expect "Client>"
send "WRITE test_exec.txt 0\r"
expect "Client:"
send "0 echo\r"
expect "Client:"
send "1 Testing\r"
expect "Client:"
send "2 execution.\r"
expect "Client:"
send "ETIRW\r"
expect "Write Successful"
expect "Client>"
send "EXEC test_exec.txt\r"
expect "Testing execution"
expect "Client>"
send "EXIT\r"
expect eof
EOF
chmod +x exec_test.exp
./exec_test.exp > /dev/null 2>&1
check_result
rm -f exec_test.exp

# ==========================================
# TEST 19: REMACCESS - Remove access
# ==========================================
print_test "REMACCESS - Removing user2's access"
expect client_test_input user1 "REMACCESS test_create.txt user2" 2>&1 | grep -q "successfully"
check_result

# ==========================================
# TEST 20: Verify access removed
# ==========================================
print_test "READ - User2 reading after access removed (should fail)"
expect client_test_input user2 "READ test_create.txt" 2>&1 | grep -q "Permission denied"
check_result

# ==========================================
# TEST 21: DELETE - Delete own file
# ==========================================
print_test "DELETE - User2 deleting their own file"
expect client_test_input user2 "DELETE test_user2.txt" 2>&1 | grep -q "deleted successfully"
check_result

# ==========================================
# TEST 22: DELETE - Unauthorized delete
# ==========================================
print_test "DELETE - User2 attempting to delete user1's file (should fail)"
expect client_test_input user2 "DELETE test_create.txt" 2>&1 | grep -q "Permission denied"
check_result

# ==========================================
# TEST 23: DELETE - Owner deleting file
# ==========================================
print_test "DELETE - Owner deleting their file"
expect client_test_input user1 "DELETE test_create.txt" 2>&1 | grep -q "deleted successfully"
check_result

# ==========================================
# TEST 24: DELETE - Deleting exec file
# ==========================================
print_test "DELETE - Cleaning up exec test file"
expect client_test_input user1 "DELETE test_exec.txt" > /dev/null 2>&1
check_result

# ==========================================
# TEST 25: VIEW - Verify deletions
# ==========================================
print_test "VIEW - Verifying files were deleted"
OUTPUT=$(expect client_test_input user1 "VIEW" 2>&1)
! echo "$OUTPUT" | grep -q "test_create.txt" && \
! echo "$OUTPUT" | grep -q "test_user2.txt"
check_result

# ==========================================
# Print Results
# ==========================================
echo -e "\n${BLUE}═══════════════════════════════════════════════════════${NC}"
echo -e "${BLUE}                    TEST SUMMARY                       ${NC}"
echo -e "${BLUE}═══════════════════════════════════════════════════════${NC}"
echo -e "${GREEN}Tests Passed: $TESTS_PASSED${NC}"
echo -e "${RED}Tests Failed: $TESTS_FAILED${NC}"
echo -e "Total Tests: $TEST_NUM"
echo -e "${BLUE}═══════════════════════════════════════════════════════${NC}"

# Calculate percentage
if [ $TEST_NUM -gt 0 ]; then
    PERCENTAGE=$((TESTS_PASSED * 100 / TEST_NUM))
    echo -e "\nSuccess Rate: ${GREEN}${PERCENTAGE}%${NC}"
fi

# Cleanup
cleanup

# Exit with appropriate code
if [ $TESTS_FAILED -eq 0 ]; then
    echo -e "\n${GREEN}✓ All tests passed!${NC}\n"
    exit 0
else
    echo -e "\n${RED}✗ Some tests failed!${NC}\n"
    exit 1
fi
