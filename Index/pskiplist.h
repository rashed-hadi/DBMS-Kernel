// DBMS - Database Management System
// Author - Rashed Hadi

#pragma once

#include "../Storage/buffer_manager.h"
#include "../Storage/page.h"
#include "../Storage/table.h"
#include <Include/types.h>

// Persistent skip list index (incomplete)
// - Same interface as skiplist.h but nodes are stored as records in a Table
// - next[] pointers are RIDs instead of raw pointers, surviving process restart
// - Table member is currently commented out - not yet functional
// - See skiplist.h for the in-memory variant (active implementation)

namespace dbms_kernal {

// Skip list node (tower)
struct PSkipListNode {
  static const uint8_t kInvalidLevels = 0;

  // Tower height
  uint32_t nlevels;

  // Key size
  uint32_t key_size;

  // Payload size
  uint32_t payload_size;

  // Pointer to the next node. The i-th element represents the (i+1)th level
  RID next[SKIP_LIST_MAX_LEVEL];

  // Key and payload (must be the last field of this struct)
  char data[0];

  PSkipListNode(uint32_t nlevels, uint32_t ksize, uint32_t vsize)
      : nlevels(nlevels), key_size(ksize), payload_size(vsize) {}
  PSkipListNode() : nlevels(kInvalidLevels) {}
  ~PSkipListNode() {}

  char *GetKey() { return data; }
  char *GetPayload() { return data + key_size; }
};

// Skip list that maps keys to RIDs
struct PSkipList {
  // Constructor - create a skip list
  PSkipList(std::string name, uint32_t key_size, uint32_t payload_size);

  // Destructor
  ~PSkipList();

  // Insert a key - data entry mapping into the skip list index
  // @key: pointer to the key
  // @payload: pointer to the payload (the "data entry")
  bool Insert(const char *key, const char *payload);

  // Search for a key in the skip list
  // @key: pointer to the key
  // @out_payload: the data entry corresponding to the search key
  bool Search(const char *key, char *out_payload);

  // Delete a key from the index
  // @key: pointer to the key
  bool Delete(const char *key);

  // Update the data entry with a new data entry
  // @key: target key
  // @payload: new payload
  bool Update(const char *key, const char *payload);

  // Scan and return multiple keys/payloads
  // @start_key: start (smallest) key of the scan operation
  // @nkeys: number of keys to scan
  // @inclusive: whether the result (nkeys) includes [start_key] (and the
  // payload)
  // @out_records: pointer to a vector to stores the scan result
  void Scan(const char *start_key, uint32_t nkeys, bool inclusive,
            std::vector<std::pair<char *, char *>> *out_records);

  // Create a new skip list node (tower)
  // @levels: height of this tower
  // @key: pointer to the key
  // @payload: data entry
  RID NewNode(uint32_t levels, const char *key, const char *payload);

  // Key size supported - should match the size recorded in node
  uint32_t key_size;

  // Payload size supported - should match the size recorded in node
  uint32_t payload_size;

  // Dummy head tower
  RID head;

  // Dummy tail tower
  RID tail;

  // Current height of the skip list
  uint32_t height;

  // Table table;
};

}  // namespace dbms_kernal
