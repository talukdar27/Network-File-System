# Quick Reference: Corrected Test Case

## Corrections Made:
1. **Index 4 → Index 3**: When inserting after "a" (index 2), use index 3, not 4
2. **Sentence 2 → Sentence 1**: Last WRITE operation should be sentence 1, not 2

---

## Complete Corrected Test Sequence:

```
# Step 1: Create and write first sentence
CREATE mouse.txt
WRITE mouse.txt 0
1 Im just a mouse.
ETIRW
READ mouse.txt
# Output: Im just a mouse.

# Step 2: Append second sentence
WRITE mouse.txt 1
1 I dont like PNS
ETIRW
READ mouse.txt
# Output: Im just a mouse. I dont like PNS

# Step 3: Test error - invalid sentence index
WRITE mouse.txt 2
# ERROR: Sentence index out of range.

# Step 4: Insert word into sentence 1
WRITE mouse.txt 1
3 T-T
ETIRW
READ mouse.txt
# Output: Im just a mouse. I dont like T-T PNS

# Step 5: Insert multiple words non-sequentially into sentence 0
WRITE mouse.txt 0
3 deeply mistaken hollow lil gei-fwen  # CORRECTED: was 4, now 3
6 pocket-sized
ETIRW
READ mouse.txt
# Output: Im just a deeply mistaken hollow lil gei-fwen pocket-sized mouse. I dont like T-T PNS

# Step 6: Insert delimiter and word at beginning of sentence 1
WRITE mouse.txt 1  # CORRECTED: was 2, now 1
5 and AAD. aaaah
0 But,
ETIRW
READ mouse.txt
# Output: Im just a deeply mistaken hollow lil gei-fwen pocket-sized mouse. But, I dont like T-T PNS and AAD. aaaah.
```

---

## Key Corrections:

| Original | Corrected | Reason |
|----------|-----------|--------|
| `WRITE mouse.txt 0`<br>`4 deeply...` | `WRITE mouse.txt 0`<br>`3 deeply...` | After "a" (index 2), next index is 3 |
| `WRITE mouse.txt 2` | `WRITE mouse.txt 1` | Only 2 sentences exist (0 and 1) |

---

## Word Index Reference:

**Sentence 0 after Step 1:**
- Index 0: Im
- Index 1: just  
- Index 2: a
- Index 3: mouse.

**After Step 5 insertions:**
- Index 0: Im
- Index 1: just
- Index 2: a
- Index 3: deeply mistaken hollow lil gei-fwen
- Index 4-5: (empty gaps - skipped)
- Index 6: pocket-sized
- Index 7: (empty gap - skipped)
- Index 8: mouse.

