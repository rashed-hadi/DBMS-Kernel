// DBMS - Database Management System
// Author - Rashed Hadi

#pragma once

#include "../yase_internal.h"
#include <gtest/gtest_prod.h>

// In-memory skip list index (active implementation)
// - Nodes are heap-allocated C++ structs linked by raw pointers
// - Data does not survive process restart
// - Per-level pthread_rwlock_t latches for concurrent access
// - Maps key -> RID (Alternative 2 unclustered index)
// - See pskiplist.h for the persistent variant (incomplete)

namespace yase {

// Skip list node (tower)
struct SkipListNode {
  static const uint8_t kInvalidLevels = 0;

  // Tower height
  uint32_t nlevels;

  // Key size
  uint32_t key_size;

  // Payload size
  uint32_t payload_size;

  // Pointer to the next node. The i-th element represents the (i+1)th level
  SkipListNode *next[SKIP_LIST_MAX_LEVEL];

  // Key and payload (must be the last field of this struct)
  char data[0];

  SkipListNode(uint32_t nlevels, uint32_t ksize, uint32_t vsize)
      : nlevels(nlevels), key_size(ksize), payload_size(vsize) {}
  SkipListNode() : nlevels(kInvalidLevels), key_size(-1), payload_size(-1) {}
  ~SkipListNode() {}

  char *GetKey() { return data; }
  char *GetPayload() { return data + key_size; }
};

// Skip list that maps keys to data entries
struct SkipList {
  // Constructor - create a skip list
  SkipList(uint32_t key_size, uint32_t payload_size);

  // Destructor
  ~SkipList();

  // Insert a key - data entry mapping into the skip list index
  bool Insert(const char *key, const char *payload);

  // Search for a key in the skip list
  // Returns true/false if the key is found/not found
  bool Search(const char *key, char *out_payload);

  // Delete a key from the index
  // Returns true if the index entry is successfully deleted, false if the key
  // does not exist
  bool Delete(const char *key);

  // Update the data entry with a new data entry
  bool Update(const char *key, const char *payload);

  // Scan and return multiple keys/payloads
  // inclusive: whether the result (nkeys) includes [start_key] (and the
  // payload)
  void Scan(const char *start_key, uint32_t nkeys, bool inclusive,
            std::vector<std::pair<char *, char *>> *out_records);

  // Create a new skip list node (tower)
  SkipListNode *NewNode(uint32_t levels, const char *key, const char *payload);

  uint32_t getRandomHeight();

  // Key size supported - should match the size recorded in node
  uint32_t key_size;

  // Payload size supported - should match the size recorded in node
  uint32_t payload_size;

  // Dummy head tower
  SkipListNode head;

  // Dummy tail tower
  SkipListNode tail;

  // Current height of the skip list
  uint32_t height;

  pthread_rwlock_t latches[SKIP_LIST_MAX_LEVEL];
  pthread_mutex_t height_mutex;
};

} // namespace yase
