# Corrected Test Case for WRITE Operation

Based on TA clarifications:
- Word indices are **0-based**
- Example had indexing error: should be index 3, not 4
- Last WRITE should be sentence 1, not 2

---

## Test Case: Word-Level Insertion with Non-Sequential Indices

### Step 1: Create file and write first sentence

```
Client: CREATE mouse.txt
✓ File Created Successfully!

Client: WRITE mouse.txt 0  # Adding to the start of file

Client: 1 Im just a mouse.

Client: ETIRW
Write Successful!

Client: READ mouse.txt
Im just a mouse.
```

**Note:** Word indices in sentence 0: (0) Im, (1) just, (2) a, (3) mouse.

---

### Step 2: Append second sentence

```
Client: WRITE mouse.txt 1  # In essence, appending to the file

Client: 1 I dont like PNS

Client: ETIRW
Write Successful!

Client: READ mouse.txt
Im just a mouse. I dont like PNS
```

**Note:** Word indices in sentence 1: (0) I, (1) dont, (2) like, (3) PNS

---

### Step 3: Test error handling - invalid sentence index

```
Client: WRITE mouse.txt 2  # Caveat: note the lack of delimiter after last sentence. There are only 2 sentences.

ERROR: Sentence index out of range.
```

**Note:** Similarly for word indexes (negative or > number of words + 1, should result in errors)

---

### Step 4: Insert word into existing sentence

```
Client: WRITE mouse.txt 1  # Inserting into the second sentence

Client: 3 T-T

Client: ETIRW
Write Successful!

Client: READ mouse.txt
Im just a mouse. I dont like T-T PNS
```

**Note:** Inserted "T-T" at word index 3 in sentence 1, which pushes "PNS" to index 4.

---

### Step 5: Insert multiple words non-sequentially into first sentence

```
Client: WRITE mouse.txt 0  # Inserting multiple times into a sentence

Client: 3 deeply mistaken hollow lil gei-fwen  # CORRECTED: was index 4, should be 3
# Inserts after "a" (index 2), so "mouse." moves to index 8
# Result: Im just a deeply mistaken hollow lil gei-fwen mouse.

Client: 6 pocket-sized  # Inserts at index 6 (between "gei-fwen" and "mouse.")
# Result: Im just a deeply mistaken hollow lil gei-fwen pocket-sized mouse.

Client: ETIRW
Write Successful!

Client: READ mouse.txt
Im just a deeply mistaken hollow lil gei-fwen pocket-sized mouse. I dont like T-T PNS
```

**Word structure after insertions:**
- Index 0: Im
- Index 1: just
- Index 2: a
- Index 3: deeply mistaken hollow lil gei-fwen
- Index 4: (empty gap - skipped)
- Index 5: (empty gap - skipped)
- Index 6: pocket-sized
- Index 7: (empty gap - skipped)
- Index 8: mouse.

**Final sentence:** "Im just a deeply mistaken hollow lil gei-fwen pocket-sized mouse."

---

### Step 6: Insert sentence delimiter and word at beginning

```
Client: WRITE mouse.txt 1  # CORRECTED: was sentence 2, should be 1
# Inserting a sentence delimiter into sentence 1

Client: 5 and AAD. aaaah  # Inserts delimiter, creating new sentences
# Current sentence 1: "I dont like T-T PNS"
# After insertion at index 5: "I dont like T-T PNS and AAD. aaaah"
# This creates: [I dont like T-T PNS and AAD.] [aaaah]
# Active sentence remains at index 1

Client: 0 But,  # Inserts at beginning of sentence 1
# New sentence 1: [But, I dont like T-T PNS and AAD.] [aaaah]

Client: ETIRW
Write Successful!

Client: READ mouse.txt
Im just a deeply mistaken hollow lil gei-fwen pocket-sized mouse. But, I dont like T-T PNS and AAD. aaaah.
```

**Final structure:**
- Sentence 0: "Im just a deeply mistaken hollow lil gei-fwen pocket-sized mouse."
- Sentence 1: "But, I dont like T-T PNS and AAD."
- Sentence 2: "aaaah."

---

## Key Points:

1. **Word indices are 0-based**: First word is at index 0, second at index 1, etc.

2. **Non-sequential indices are allowed**: You can insert at index 3, then 6, then 0 in any order.

3. **Gaps are handled**: If you insert at index 6 when only 4 words exist, indices 4-5 remain empty and are skipped during rebuild.

4. **Updates are applied in order**: Later updates operate on the already-modified sentence state.

5. **Multiple writes = single operation**: All word updates within one WRITE session (until ETIRW) are treated as a single operation for UNDO.

6. **Error handling**:
   - Negative word indices → Error
   - Word index > current word count + reasonable buffer → Error (but allows some expansion)
   - Sentence index out of range → Error
   - Attempting to write without access → Error
   - Attempting to write a locked sentence → Error

---

## Expected Behavior Summary:

- ✅ Supports non-sequential word indices
- ✅ Handles gaps in word array (skips empty entries)
- ✅ Applies updates incrementally (later updates see previous changes)
- ✅ Treats all updates in one WRITE session as single operation
- ✅ Proper error handling for invalid indices
- ✅ Sentence delimiters create new sentences correctly
- ✅ Maintains word order based on indices

