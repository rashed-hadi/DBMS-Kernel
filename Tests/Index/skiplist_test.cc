// DBMS - Database Management System
// Author - Rashed Hadi

#include <cstddef>
#include <cstdint>
#include <thread>

#include <glog/logging.h>
#include <gtest/gtest.h>

#include <Index/skiplist.h>
#include <vector>

namespace dbms_kernel {

class SkipListTest : public ::testing::Test {
 protected:
  SkipList *slist;

  void SetUp() override {
    slist = nullptr;
  }

  void TearDown() override {
    if (slist) {
      delete slist;
    }
    slist = nullptr;
  }

  void NewSkipList(uint32_t key_size, uint32_t payload_size) {
    slist = new SkipList(key_size, payload_size);
  }
};

// --------------
// Initialization
// --------------

// Empty list with pointers properly set up
TEST_F(SkipListTest, Init) {
  NewSkipList(8, 8);

  ASSERT_EQ(slist->key_size, 8);
  for (uint32_t i = 0; i < SKIP_LIST_MAX_LEVEL; ++i) {
    ASSERT_EQ(slist->head.next[i], &slist->tail);
    ASSERT_EQ(slist->tail.next[i], nullptr);
  }
  ASSERT_EQ(slist->height, 1);
}

// -------
// NewNode
// -------

// NewNode with a level exceeding SKIP_LIST_MAX_LEVEL should return null
TEST_F(SkipListTest, NewNodeTooHigh) {
  NewSkipList(8, 8);
  uint64_t value = 0xfeedbeef;
  std::string key("testkey");

  // Level greater than max, should fail
  SkipListNode *node = slist->NewNode(100, key.c_str(), (char *)&value);
  ASSERT_FALSE(node);
  free(node);
}

// NewNode with a valid level should allocate a node with correct key, payload, and next pointers
TEST_F(SkipListTest, NewNode) {
  NewSkipList(8, 8);
  uint64_t value = 0xfeedbeef;
  std::string key("testkey1");

  // This one should succeed
  SkipListNode *node = slist->NewNode(4, key.c_str(), (char *)&value);
  ASSERT_TRUE(node);

  // Check level and value
  ASSERT_EQ(node->nlevels, 4);
  ASSERT_EQ(*(uint64_t *)node->GetPayload(), value);

  // Check key
  int cmp = memcmp(key.c_str(), node->GetKey(), 8);
  ASSERT_EQ(cmp, 0);

  // Check next pointers
  for (uint32_t i = 0; i < SKIP_LIST_MAX_LEVEL; ++i) {
    ASSERT_EQ(node->next[i], nullptr);
  }

  free(node);
}

// ------
// Guards
// ------

// Null key passed to Insert, Search, Delete, Update, and NewNode should all be rejected
TEST_F(SkipListTest, GuardsCheck) {
  NewSkipList(8, 8);
  uint64_t value = 0xfeedbeef;

  // Insert with null key should fail
  bool success = slist->Insert(nullptr, (char *)&value);
  ASSERT_FALSE(success);

  // Search with null key should fail
  uint64_t out = 0;
  bool found = slist->Search(nullptr, (char *)&out);
  ASSERT_FALSE(found);

  // Delete with null key should fail
  success = slist->Delete(nullptr);
  ASSERT_FALSE(success);

  // Update with null key should fail
  success = slist->Update(nullptr, (char *)&value);
  ASSERT_FALSE(success);

  // NewNode with null key should fail
  SkipListNode *node = slist->NewNode(4, nullptr, (char *)&value);
  ASSERT_FALSE(node);
}

// ---------------
// Insert / Search
// ---------------

// Insert one key
TEST_F(SkipListTest, SingleInsertSearch) {
  NewSkipList(8, 8);
  uint64_t value = 0xfeedbeef;
  std::string key("testkeyk");

  bool success = slist->Insert(key.c_str(), (char *)&value);
  ASSERT_TRUE(success);

  // Read it back
  uint64_t v = 0;
  bool found = slist->Search(key.c_str(), (char *)&v);
  ASSERT_TRUE(found);
  ASSERT_EQ(value, v);
}

// Insert an existed key
TEST_F(SkipListTest, InsertExisted) {
  NewSkipList(8, 8);
  uint64_t value = 0xfeedbeef;
  std::string key("testkeyk");

  bool success = slist->Insert(key.c_str(), (char *)&value);
  ASSERT_TRUE(success);

  // Insert again
  success = slist->Insert(key.c_str(), (char *)&value);
  ASSERT_FALSE(success);
}

// Search on an empty list and search for a key that was never inserted should both return false
TEST_F(SkipListTest, SearchNonExist) {
  NewSkipList(8, 8);
  std::string key("11111111");

  // Empty, should turn up nothing
  uint64_t v = 0;
  bool found = slist->Search(key.c_str(), (char *)&v);
  ASSERT_FALSE(found);

  // Insert than search for a different key
  uint64_t value = 0xfeedbeef;
  bool success = slist->Insert(key.c_str(), (char *)&value);
  ASSERT_TRUE(success);

  std::string search_key("11111112");
  found = slist->Search(search_key.c_str(), (char *)&value);
  ASSERT_FALSE(found);
}

// ------
// Update
// ------

// Update on a missing key should fail; after insert, update should change the stored value
TEST_F(SkipListTest, Update) {
  NewSkipList(8, 8);
  std::string key("11111111");

  // Empty, should fail
  uint64_t value1 = 1;
  bool success = slist->Update(key.c_str(), (char *)&value1);
  ASSERT_FALSE(success);

  // Insert
  success = slist->Insert(key.c_str(), (char *)&value1);
  ASSERT_TRUE(success);
  uint64_t value11 = 0;
  bool found = slist->Search(key.c_str(), (char *)&value11);
  ASSERT_TRUE(found);
  ASSERT_EQ(value1, value11);

  // Now update, should succeed
  uint64_t value2 = 2;
  success = slist->Update(key.c_str(), (char *)&value2);
  ASSERT_TRUE(success);

  // Search should return value2
  uint64_t value22;
  found = slist->Search(key.c_str(), (char *)&value22);
  ASSERT_EQ(value2, value22);
}

// ------
// Delete
// ------

// Delete on empty list
TEST_F(SkipListTest, DeleteEmpty) {
  NewSkipList(8, 8);
  std::string key1("11111111");

  // Should fail list empty
  bool success = slist->Delete(key1.c_str());
  ASSERT_FALSE(success);
}

// Delete keys and verify gone; deleting a non-existent key should return false
TEST_F(SkipListTest, Delete) {
  NewSkipList(8, 8);
  std::string key1("11111111");
  std::string key2("11111112");

  uint64_t value1 = 1;
  uint64_t value_out = 0;

  // Insert
  bool success = slist->Insert(key1.c_str(), (char *)&value1);
  ASSERT_TRUE(success);

  // Delete non existent should fail
  success = slist->Delete(key2.c_str());
  ASSERT_FALSE(success);

  // Delete inserted
  success = slist->Delete(key1.c_str());
  ASSERT_TRUE(success);

  bool found = slist->Search(key1.c_str(), (char *)&value_out);
  ASSERT_FALSE(found);
}

// Delete and reinsert the same key; the key should be findable again after reinsertion
TEST_F(SkipListTest, DeleteReinsert) {
  NewSkipList(8, 8);
  std::string key1("11111111");
  uint64_t value1 = 1;
  uint64_t value2 = 0;

  // Insert
  bool success = slist->Insert(key1.c_str(), (char *)&value1);
  ASSERT_TRUE(success);

  bool found = slist->Search(key1.c_str(), (char *)&value2);
  ASSERT_TRUE(found);

  // Delete and confirm
  success = slist->Delete(key1.c_str());
  ASSERT_TRUE(success);

  found = slist->Search(key1.c_str(), (char *)&value2);
  ASSERT_FALSE(found);

  // Reinsert and confirm
  success = slist->Insert(key1.c_str(), (char *)&value1);
  ASSERT_TRUE(success);

  found = slist->Search(key1.c_str(), (char *)&value2);
  ASSERT_TRUE(found);
  ASSERT_EQ(value2, value1);
}

// Inserting many keys raises height above 1; deleting all of them should shrink height back to 1
TEST_F(SkipListTest, DeleteShrink) {
  NewSkipList(8, 8);
  static const uint64_t kKeys = 1000;

  for (uint64_t k = 1; k <= kKeys; ++k) {
    bool success = slist->Insert((const char *)&k, (char *)&k);
    ASSERT_TRUE(success);
  }

  // With 1000 inserts and random levels over [1, SKIP_LIST_MAX_LEVEL],
  // height should have grown past 1
  ASSERT_GT(slist->height, 1);

  // Delete all keys
  for (uint64_t k = 1; k <= kKeys; ++k) {
    bool success = slist->Delete((const char *)&k);
    ASSERT_TRUE(success);
  }

  // All upper levels are now empty; height should have returned to 1
  ASSERT_EQ(slist->height, 1);

  // Structurally, head should point directly to tail at level 0
  ASSERT_EQ(slist->head.next[0], &slist->tail);
}

// Ensure list returns to clean state
TEST_F(SkipListTest, DeleteReset) {
  NewSkipList(8, 8);
  static const uint64_t kKeys = 1000;

  //insert 1000 keys
  for (uint64_t k = 1; k <= kKeys; ++k) {
    bool success = slist->Insert((const char *)&k, (char *)&k);
    ASSERT_TRUE(success);
  }

  // Delete all keys
  for (uint64_t k = 1; k <= kKeys; ++k) {
    bool success = slist->Delete((const char *)&k);
    ASSERT_TRUE(success);
  }

  // state should be empty and unchanged
  for (uint32_t i = 0; i < SKIP_LIST_MAX_LEVEL; ++i) {
    ASSERT_EQ(slist->head.next[i], &slist->tail);
    ASSERT_EQ(slist->tail.next[i], nullptr);
  }
  ASSERT_EQ(slist->height, 1);
}

// ----------------------
// Structural integrity
// ----------------------

// Check all nodes are sorted
TEST_F(SkipListTest, SortedList) {
  NewSkipList(8, 8);
  static const uint64_t kKeys = 1024;

  for (uint64_t k = 1; k <= kKeys; ++k) {
    bool success = slist->Insert((const char *)&k, (char *)&k);
    ASSERT_TRUE(success);
  }

  SkipListNode *curr = &slist->head;
  ASSERT_NE(curr->next[0], nullptr);
  ASSERT_NE(curr->next[0], &slist->tail);

  uint64_t nkeys = 0;
  curr = curr->next[0];
  uint64_t prev_key = ~uint64_t{0};
  while (curr != &slist->tail) {
    if (prev_key == ~uint64_t{0}) {
      ASSERT_EQ(nkeys, 0);
    } else {
      int cmp = memcmp(&prev_key, curr->GetKey(), 8);
      ASSERT_LE(cmp, 0);
    }
    prev_key = *(uint64_t*)&curr->GetKey()[0];
    ASSERT_GE(curr->nlevels, 1);
    curr = curr->next[0];
    ++nkeys;
  }
  ASSERT_EQ(&slist->tail, curr);
  ASSERT_EQ(slist->tail.next[0], nullptr);
  ASSERT_EQ(nkeys, kKeys);
}

// -----------------------
// Mixed single-threaded
// -----------------------

// Insert 100 keys, read them all back, then delete odd keys and verify they are gone
TEST_F(SkipListTest, InsertSearchDelete) {
  NewSkipList(8, 8);

  // Insert 100 keys
  static const uint64_t kKeys = 100;
  for (uint64_t k = 1; k <= kKeys; ++k) {
    uint64_t value = k * 2;
    bool success = slist->Insert((const char *)&k, (char *)&value);
    ASSERT_TRUE(success);
  }
  LOG(INFO) << "Insert succeeded";

  // Read the inserted keys back
  for (uint64_t k = 1; k <= kKeys; ++k) {
    uint64_t r = 0;
    bool found = slist->Search((const char *)&k, (char *)&r);
    ASSERT_TRUE(found);
    ASSERT_EQ(r, k * 2);
  }

  LOG(INFO) << "Read succeeded";

   // Delete some inserted keys
  for (uint64_t k = 0; k < kKeys; ++k) {
    if (k % 2) {
      bool success = slist->Delete((const char *)&k);
      ASSERT_TRUE(success);
      // Read should fail now
      uint64_t r = 0;
      bool found = slist->Search((char *)&k, (char *)&r);
      ASSERT_FALSE(found);
    }
  }
}

// ----
// Scan
// ----

// Scan starting from an existing key should return exactly nkeys results in sorted order
TEST_F(SkipListTest, ForwardScanInclusive) {
  NewSkipList(8, 8);

  static const uint64_t kKeys = 200;
  uint64_t start_key = 1;
  for (uint64_t i = 1; i <= kKeys; ++i) {
    bool success = slist->Insert((const char *)&i, (char *)&i);
    ASSERT_TRUE(success);
  }

  std::vector<std::pair<char *, char *> > result;
  static const uint32_t nkeys = 10;
  slist->Scan((const char *)&start_key, nkeys, true, &result);
  ASSERT_EQ(result.size(), nkeys);

  for (uint32_t i = 1; i < result.size(); ++i) {
    auto &prev = result[i - 1];
    auto &r = result[i];
    int cmp = memcmp(prev.first, r.first, slist->key_size);
    ASSERT_LT(cmp, 0);
  }

  // Recycle memory allocated for keys
  for (auto &r : result) {
    free(r.first);
    free(r.second);
  }
}

// Scan with inclusive=false starting from an existing key should exclude that key from results
TEST_F(SkipListTest, ForwardScanExclusive) {
  NewSkipList(8, 8);

  // insert 200 keys
  static const uint64_t kKeys = 200;
  uint64_t start_key = 1;
  for (uint64_t i = 1; i <= kKeys; ++i) {
    bool success = slist->Insert((const char *)&i, (const char *)&i);
    ASSERT_TRUE(success);
  }

  std::vector<std::pair<char *, char *> > result;
  static const uint32_t nkeys = 10;
  slist->Scan((const char *)&start_key, nkeys, false, &result);
  ASSERT_EQ(result.size(), nkeys);

  // First result must not be start_key — it should have been skipped
  ASSERT_NE(memcmp(result[0].first, &start_key, slist->key_size), 0);

  // check increasing order
  for (uint32_t i = 1; i < result.size(); ++i) {
    auto &prev = result[i - 1];
    auto &r = result[i];
    int cmp = memcmp(prev.first, r.first, slist->key_size);
    ASSERT_LT(cmp, 0);
  }

  // Recycle memory allocated for keys
  for (auto &r : result) {
    free(r.first);
    free(r.second);
  }
}

// Scan starting from a key smaller than all entries, requesting more than list size,
// should return all keys in sorted order
TEST_F(SkipListTest, ForwardScanOverask) {
  NewSkipList(8, 8);

  static const uint64_t kKeys = 6;
  for (uint64_t i = 1; i <= kKeys; ++i) {
    bool success = slist->Insert((const char *)&i, (char *)&i);
    ASSERT_TRUE(success);
  }

  std::vector<std::pair<char *, char *> > result;
  static const uint32_t nkeys = 30;

  // Non-existant, small start_key, scanning more than the list has:
  // should return all keys
  uint64_t start_key = 0;
  slist->Scan((const char *)&start_key, nkeys, true, &result);
  ASSERT_EQ(result.size(), kKeys);

  for (uint32_t i = 1; i < result.size(); ++i) {
    auto &prev = result[i - 1];
    auto &r = result[i];
    int cmp = memcmp(prev.first, r.first, slist->key_size);
    ASSERT_LT(cmp, 0);
  }

  // Recycle memory allocated for keys
  for (auto &r : result) {
    free(r.first);
    free(r.second);
  }
}

// Scan with a null start key should scan from the beginning of the list and return nkeys results
TEST_F(SkipListTest, ScanNullKey) {
  NewSkipList(8, 8);

  static const uint64_t kKeys = 200;
  for (uint64_t i = 1; i <= kKeys; ++i) {
    bool success = slist->Insert((const char *)&i, (char *)&i);
    ASSERT_TRUE(success);
  }

  // Null start key means scan from the first node
  static const uint32_t nkeys = 50;
  std::vector<std::pair<char *, char *>> result;
  slist->Scan(nullptr, nkeys, true, &result);

  // Should return exactly nkeys results
  ASSERT_EQ(result.size(), nkeys);

  // First result should be the smallest key (1)
  uint64_t first_key = *(uint64_t *)result[0].first;
  ASSERT_EQ(first_key, 1UL);

  // All results should be in sorted order
  for (uint32_t i = 1; i < result.size(); ++i) {
    int cmp = memcmp(result[i - 1].first, result[i].first, slist->key_size);
    ASSERT_LT(cmp, 0);
  }

  // Recycle memory allocated for keys
  for (auto &r : result) {
    free(r.first);
    free(r.second);
  }
}

// Scan on an empty list should return zero results
TEST_F(SkipListTest, ScanEmptyList) {
  NewSkipList(8, 8);

  std::vector<std::pair<char *, char *>> result;
  uint64_t start_key = 1;
  slist->Scan((const char *)&start_key, 10, true, &result);
  ASSERT_EQ(result.size(), 0UL);
}

// Scan requesting zero keys should return zero results
TEST_F(SkipListTest, ScanZeroKeys) {
  NewSkipList(8, 8);

  static const uint64_t kKeys = 50;
  for (uint64_t i = 1; i <= kKeys; ++i) {
    bool success = slist->Insert((const char *)&i, (char *)&i);
    ASSERT_TRUE(success);
  }

  std::vector<std::pair<char *, char *>> result;
  uint64_t start_key = 1;
  slist->Scan((const char *)&start_key, 0, true, &result);
  ASSERT_EQ(result.size(), 0UL);
}

// Scan with a start key larger than every key in the list should return zero results
TEST_F(SkipListTest, ScanPastEnd) {
  NewSkipList(8, 8);

  static const uint64_t kKeys = 50;
  for (uint64_t i = 1; i <= kKeys; ++i) {
    bool success = slist->Insert((const char *)&i, (char *)&i);
    ASSERT_TRUE(success);
  }

  std::vector<std::pair<char *, char *>> result;
  uint64_t start_key = kKeys + 1;
  slist->Scan((const char *)&start_key, 10, true, &result);
  ASSERT_EQ(result.size(), 0UL);
}

// -----------
// Concurrency
// -----------

void DeletePartition(uint32_t thread_id, uint32_t num_threads,
                     uint32_t keys_per_thread, SkipList *slist) {
  for (uint64_t k = 0; k < keys_per_thread; ++k) {
    uint64_t key = k * num_threads + thread_id;
    bool success = slist->Delete((const char *)&key);
    ASSERT_TRUE(success);
  }
}

void UpdatePartition(uint32_t thread_id, uint32_t num_threads,
                     uint32_t keys_per_thread, SkipList *slist) {
  for (uint64_t k = 0; k < keys_per_thread; ++k) {
    uint64_t key = k * num_threads + thread_id;
    uint64_t new_value = key + 1000;
    bool success = slist->Update((const char *)&key, (const char *)&new_value);
    ASSERT_TRUE(success);
  }
}

void InsertSearch(uint32_t thread_id, dbms_kernel::SkipList *slist) {
  static const uint64_t kKeys = 100;
  for (uint64_t k = 0; k < kKeys; ++k) {
    uint64_t key = k;
    key = k * 4 + thread_id;
    bool success = slist->Insert((char *)&key, (char *)&key);
    ASSERT_TRUE(success);

    // Issue a search for non-existant key
    key = 400 + k;
    uint64_t value = 0;
    bool found = slist->Search((char *)&key, (char *)&value);
    ASSERT_FALSE(found);
  }
}

// Scanner threads issue repeated Scans while inserters, updaters, and deleters run
// concurrently; every scan batch must be strictly sorted and level-0 must be intact after
TEST_F(SkipListTest, ConcurrentScan) {
  NewSkipList(8, 8);
  static const uint64_t kKeys = 1000;
  static const uint32_t kScansPerThread = 50;
  static const uint32_t kScanWidth = 20;

  // Pre-insert base keys [1, kKeys]
  for (uint64_t k = 1; k <= kKeys; ++k) {
    bool success = slist->Insert((const char *)&k, (const char *)&k);
    ASSERT_TRUE(success);
  }

  std::vector<std::thread *> threads;

  // 2 inserter threads: each inserts a non-overlapping range above the base keys
  for (uint32_t i = 0; i < 2; ++i) {
    threads.push_back(new std::thread([&, i]() {
      for (uint64_t k = 0; k < kKeys; ++k) {
        uint64_t key = kKeys + (uint64_t)(i + 1) * kKeys + k;
        slist->Insert((const char *)&key, (const char *)&key);
      }
    }));
  }

  // 2 deleter threads: each deletes its own stride of base keys (no overlap between them)
  for (uint32_t i = 0; i < 2; ++i) {
    threads.push_back(new std::thread([&, i]() {
      for (uint64_t k = i + 1; k <= kKeys; k += 2) {
        slist->Delete((const char *)&k);
      }
    }));
  }

  // 2 updater threads: both update the base range to different values
  for (uint32_t i = 0; i < 2; ++i) {
    threads.push_back(new std::thread([&, i]() {
      for (uint64_t k = 1; k <= kKeys; ++k) {
        uint64_t new_value = k + (uint64_t)(i + 1) * 1000;
        slist->Update((const char *)&k, (const char *)&new_value);
      }
    }));
  }

  // 2 scanner threads: repeatedly scan from different start points
  // and verify each returned batch is strictly sorted
  for (uint32_t i = 0; i < 2; ++i) {
    threads.push_back(new std::thread([&, i]() {
      uint64_t start_key = (uint64_t)i * (kKeys / 2);
      for (uint32_t s = 0; s < kScansPerThread; ++s) {
        std::vector<std::pair<char *, char *>> result;
        slist->Scan((const char *)&start_key, kScanWidth, true, &result);

        for (uint32_t j = 1; j < result.size(); ++j) {
          int cmp = memcmp(result[j - 1].first, result[j].first, slist->key_size);
          ASSERT_LT(cmp, 0);
        }

        for (auto &r : result) {
          free(r.first);
          free(r.second);
        }
      }
    }));
  }

  for (auto &t : threads) {
    t->join();
    delete t;
  }

  // Structural integrity: level-0 must still be strictly sorted after all threads complete
  SkipListNode *curr = slist->head.next[0];
  bool first = true;
  uint64_t prev_key = 0;
  while (curr != &slist->tail) {
    if (!first) {
      int cmp = memcmp(&prev_key, curr->GetKey(), slist->key_size);
      ASSERT_LT(cmp, 0);
    }
    prev_key = *(uint64_t *)curr->GetKey();
    first = false;
    curr = curr->next[0];
  }
}

// New tests with four threads inserting non-overlapping keys
TEST_F(SkipListTest, ConcurrentInsertSearch) {
  // Initialize a skip list that supports 8-byte key
  NewSkipList(8, 8);

  static const uint32_t kThreads = 4;
  std::vector<std::thread *> threads;
  for (uint32_t i = 0; i < kThreads; ++i) {
    threads.push_back(new std::thread(InsertSearch, i, slist));
  }

  // Wait for all threads to finish
  for (auto &t : threads) {
    t->join();
    delete t;
  }
}

// Four threads concurrently delete non-overlapping key partitions
// all keys should be gone afterward
TEST_F(SkipListTest, ConcurrentDelete) {
  NewSkipList(8, 8);
  static const uint32_t kThreads = 4;
  static const uint32_t kKeysPerThread = 100;

  // Pre-insert all keys sequentially on main thread
  for (uint64_t k = 0; k < kKeysPerThread; ++k) {
    for (uint32_t t = 0; t < kThreads; ++t) {
      uint64_t key = k * kThreads + t;
      bool success = slist->Insert((const char *)&key, (const char *)&key);
      ASSERT_TRUE(success);
    }
  }

  // Each thread deletes its own partition concurrently
  std::vector<std::thread *> threads;
  for (uint32_t i = 0; i < kThreads; ++i) {
    threads.push_back(
        new std::thread(DeletePartition, i, kThreads, kKeysPerThread, slist));
  }

  for (auto &t : threads) {
    t->join();
    delete t;
  }

  // All keys should be gone
  uint64_t value = 0;
  for (uint64_t k = 0; k < kKeysPerThread; ++k) {
    for (uint32_t t = 0; t < kThreads; ++t) {
      uint64_t key = k * kThreads + t;
      bool found = slist->Search((const char *)&key, (char *)&value);
      ASSERT_FALSE(found);
    }
  }
}

// Four threads concurrently update non-overlapping key partitions; all values should reflect updates
TEST_F(SkipListTest, ConcurrentUpdate) {
  NewSkipList(8, 8);
  static const uint32_t kThreads = 4;
  static const uint32_t kKeysPerThread = 100;

  // Pre-insert all keys with initial value = key
  for (uint64_t k = 0; k < kKeysPerThread; ++k) {
    for (uint32_t t = 0; t < kThreads; ++t) {
      uint64_t key = k * kThreads + t;
      bool success = slist->Insert((const char *)&key, (const char *)&key);
      ASSERT_TRUE(success);
    }
  }

  // Each thread updates its own partition concurrently to value = key + 1000
  std::vector<std::thread *> threads;
  for (uint32_t i = 0; i < kThreads; ++i) {
    threads.push_back(
        new std::thread(UpdatePartition, i, kThreads, kKeysPerThread, slist));
  }

  for (auto &t : threads) {
    t->join();
    delete t;
  }

  // All keys should have their updated values
  for (uint64_t k = 0; k < kKeysPerThread; ++k) {
    for (uint32_t t = 0; t < kThreads; ++t) {
      uint64_t key = k * kThreads + t;
      uint64_t value = 0;
      bool found = slist->Search((const char *)&key, (char *)&value);
      ASSERT_TRUE(found);
      ASSERT_EQ(value, key + 1000);
    }
  }
}

// Four threads simultaneously insert, delete, update, and search on separate key ranges;
// final state of each range must match what that thread's operation intended
TEST_F(SkipListTest, ConcurrentOperations) {
  NewSkipList(8, 8);
  static const uint32_t kKeysPerThread = 100;

  // Key layout: each thread owns a contiguous range of kKeysPerThread keys
  // Thread 0 [0,   99]: inserts  (new keys, not pre-inserted)
  // Thread 1 [100,199]: deletes  (pre-inserted below)
  // Thread 2 [200,299]: updates  (pre-inserted below, new value = key + 2000)
  // Thread 3 [300,399]: searches (pre-inserted below, read-only)
  auto key_for = [&](uint32_t thread_id, uint64_t k) -> uint64_t {
    return thread_id * kKeysPerThread + k;
  };

  // Pre-insert keys for threads 1, 2, 3
  for (uint32_t t = 1; t < 4; ++t) {
    for (uint64_t k = 0; k < kKeysPerThread; ++k) {
      uint64_t key = key_for(t, k);
      bool success = slist->Insert((const char *)&key, (const char *)&key);
      ASSERT_TRUE(success);
    }
  }

  std::vector<std::thread *> threads;

  // Thread 0: insert new keys
  threads.push_back(new std::thread([&]() {
    for (uint64_t k = 0; k < kKeysPerThread; ++k) {
      uint64_t key = key_for(0, k);
      bool success = slist->Insert((const char *)&key, (const char *)&key);
      ASSERT_TRUE(success);
    }
  }));

  // Thread 1: delete its range
  threads.push_back(new std::thread([&]() {
    for (uint64_t k = 0; k < kKeysPerThread; ++k) {
      uint64_t key = key_for(1, k);
      bool success = slist->Delete((const char *)&key);
      ASSERT_TRUE(success);
    }
  }));

  // Thread 2: update its range to value = key + 2000
  threads.push_back(new std::thread([&]() {
    for (uint64_t k = 0; k < kKeysPerThread; ++k) {
      uint64_t key = key_for(2, k);
      uint64_t new_value = key + 2000;
      bool success = slist->Update((const char *)&key, (const char *)&new_value);
      ASSERT_TRUE(success);
    }
  }));

  // Thread 3: search its range, all should exist throughout
  threads.push_back(new std::thread([&]() {
    for (uint64_t k = 0; k < kKeysPerThread; ++k) {
      uint64_t key = key_for(3, k);
      uint64_t value = 0;
      bool found = slist->Search((const char *)&key, (char *)&value);
      ASSERT_TRUE(found);
    }
  }));

  for (auto &t : threads) {
    t->join();
    delete t;
  }

  // Thread 0's inserted keys should all be present
  for (uint64_t k = 0; k < kKeysPerThread; ++k) {
    uint64_t key = key_for(0, k);
    uint64_t value = 0;
    bool found = slist->Search((const char *)&key, (char *)&value);
    ASSERT_TRUE(found);
  }

  // Thread 1's deleted keys should all be gone
  for (uint64_t k = 0; k < kKeysPerThread; ++k) {
    uint64_t key = key_for(1, k);
    uint64_t value = 0;
    bool found = slist->Search((const char *)&key, (char *)&value);
    ASSERT_FALSE(found);
  }

  // Thread 2's updated keys should have value = key + 2000
  for (uint64_t k = 0; k < kKeysPerThread; ++k) {
    uint64_t key = key_for(2, k);
    uint64_t value = 0;
    bool found = slist->Search((const char *)&key, (char *)&value);
    ASSERT_TRUE(found);
    ASSERT_EQ(value, key + 2000);
  }

  // Thread 3's searched keys should still be present with original values
  for (uint64_t k = 0; k < kKeysPerThread; ++k) {
    uint64_t key = key_for(3, k);
    uint64_t value = 0;
    bool found = slist->Search((const char *)&key, (char *)&value);
    ASSERT_TRUE(found);
    ASSERT_EQ(value, key);
  }
}

// All four operation types race on the same key range simultaneously;
// the level-0 list must remain strictly sorted after all threads complete
TEST_F(SkipListTest, ConcurrentMixedContention) {
  NewSkipList(8, 8);
  static const uint32_t kThreadsPerOp = 2;  // 2 threads per op type = 8 total
  static const uint64_t kKeys = 10000;

  // Pre-insert all keys with value = key
  for (uint64_t k = 0; k < kKeys; ++k) {
    bool success = slist->Insert((const char *)&k, (const char *)&k);
    ASSERT_TRUE(success);
  }

  std::vector<std::thread *> threads;

  // 2 inserter threads: keys already exist but deleters may open slots
  for (uint32_t i = 0; i < kThreadsPerOp; ++i) {
    threads.push_back(new std::thread([&, i]() {
      for (uint64_t k = 0; k < kKeys; ++k) {
        uint64_t value = k + (uint64_t)(i + 1) * 100;
        slist->Insert((const char *)&k, (const char *)&value);
      }
    }));
  }

  // 2 deleter threads: race each other on the same keys
  for (uint32_t i = 0; i < kThreadsPerOp; ++i) {
    threads.push_back(new std::thread([&]() {
      for (uint64_t k = 0; k < kKeys; ++k) {
        slist->Delete((const char *)&k);
      }
    }));
  }

  // 2 updater threads: update keys that still exist
  for (uint32_t i = 0; i < kThreadsPerOp; ++i) {
    threads.push_back(new std::thread([&, i]() {
      for (uint64_t k = 0; k < kKeys; ++k) {
        uint64_t value = k + (uint64_t)(i + 1) * 1000;
        slist->Update((const char *)&k, (const char *)&value);
      }
    }));
  }

  // 2 searcher threads: read under concurrent modification
  for (uint32_t i = 0; i < kThreadsPerOp; ++i) {
    threads.push_back(new std::thread([&]() {
      for (uint64_t k = 0; k < kKeys; ++k) {
        uint64_t value = 0;
        slist->Search((const char *)&k, (char *)&value);
      }
    }));
  }

  for (auto &t : threads) {
    t->join();
    delete t;
  }

  // Structural integrity check: level-0 must still be strictly sorted
  // If locking is broken, pointer corruption would show up as out-of-order keys
  SkipListNode *curr = slist->head.next[0];
  bool first = true;
  uint64_t prev_key = 0;
  while (curr != &slist->tail) {
    if (!first) {
      int cmp = memcmp(&prev_key, curr->GetKey(), slist->key_size);
      ASSERT_LT(cmp, 0);
    }
    prev_key = *(uint64_t *)curr->GetKey();
    first = false;
    curr = curr->next[0];
  }
}

// Multiple threads all delete the same keys; exactly one thread per key should
// succeed and all keys should be gone after
TEST_F(SkipListTest, ConcurrentDeleteContention) {
  NewSkipList(8, 8);
  static const uint32_t kThreads = 4;
  static const uint32_t kKeys = 10000;

  // Pre-insert all keys
  for (uint64_t k = 0; k < kKeys; ++k) {
    bool success = slist->Insert((const char *)&k, (const char *)&k);
    ASSERT_TRUE(success);
  }

  // All threads try to delete the same keys; only one should succeed per key
  std::atomic<uint32_t> successful_deletes(0);
  std::vector<std::thread *> threads;
  for (uint32_t i = 0; i < kThreads; ++i) {
    threads.push_back(new std::thread([&]() {
      for (uint64_t k = 0; k < kKeys; ++k) {
        if (slist->Delete((const char *)&k)) {
          successful_deletes.fetch_add(1);
        }
      }
    }));
  }

  for (auto &t : threads) {
    t->join();
    delete t;
  }

  // Exactly one thread should have succeeded per key
  ASSERT_EQ(successful_deletes.load(), kKeys);

  // All keys should be gone
  uint64_t value = 0;
  for (uint64_t k = 0; k < kKeys; ++k) {
    bool found = slist->Search((const char *)&k, (char *)&value);
    ASSERT_FALSE(found);
  }
}

// Multiple threads all insert the same keys; exactly one thread per key should
// succeed and all keys should be findable after
TEST_F(SkipListTest, ConcurrentInsertContention) {
  NewSkipList(8, 8);
  static const uint32_t kThreads = 4;
  static const uint64_t kKeys = 10000;

  // All threads race to insert the same keys
  std::atomic<uint32_t> successful_inserts(0);
  std::vector<std::thread *> threads;
  for (uint32_t i = 0; i < kThreads; ++i) {
    threads.push_back(new std::thread([&]() {
      for (uint64_t k = 0; k < kKeys; ++k) {
        if (slist->Insert((const char *)&k, (const char *)&k)) {
          successful_inserts.fetch_add(1);
        }
      }
    }));
  }

  for (auto &t : threads) {
    t->join();
    delete t;
  }

  // Exactly one insert per key should have won
  ASSERT_EQ(successful_inserts.load(), kKeys);

  // All keys should be present
  uint64_t value = 0;
  for (uint64_t k = 0; k < kKeys; ++k) {
    bool found = slist->Search((const char *)&k, (char *)&value);
    ASSERT_TRUE(found);
  }
}

// Multiple threads all update the same keys simultaneously; all updates should
// succeed and every key must still exist with a value written by one of the threads
TEST_F(SkipListTest, ConcurrentUpdateContention) {
  NewSkipList(8, 8);
  static const uint32_t kThreads = 4;
  static const uint64_t kKeys = 10000;

  // Pre-insert all keys with initial value = key
  for (uint64_t k = 0; k < kKeys; ++k) {
    bool success = slist->Insert((const char *)&k, (const char *)&k);
    ASSERT_TRUE(success);
  }

  // All threads race to update the same keys; each thread writes key + (tid+1)*1000
  // so any valid final value satisfies: (value - key) % 1000 == 0 && value > key
  std::vector<std::thread *> threads;
  for (uint32_t i = 0; i < kThreads; ++i) {
    threads.push_back(new std::thread([&, i]() {
      for (uint64_t k = 0; k < kKeys; ++k) {
        uint64_t new_value = k + (uint64_t)(i + 1) * 1000;
        bool success = slist->Update((const char *)&k, (const char *)&new_value);
        ASSERT_TRUE(success);
      }
    }));
  }

  for (auto &t : threads) {
    t->join();
    delete t;
  }

  // Every key must still exist and hold a value written by one of the threads
  for (uint64_t k = 0; k < kKeys; ++k) {
    uint64_t value = 0;
    bool found = slist->Search((const char *)&k, (char *)&value);
    ASSERT_TRUE(found);
    // Value must be k + N*1000 for some N in [1, kThreads]
    ASSERT_GT(value, k);
    ASSERT_EQ((value - k) % 1000, 0UL);
    ASSERT_LE((value - k) / 1000, (uint64_t)kThreads);
  }
}

// Long keys
TEST_F(SkipListTest, LongKeys) {
  // 20-byte keys
  NewSkipList(20, 8);

  auto insert = [&](uint32_t thread_id, SkipList *slist) {
    static const uint64_t kKeys = 100;
    for (uint64_t k = 0; k < kKeys; ++k) {
      char key[20];
      // Use the high-order bits for thread id
      *(uint32_t*)&key[16] = thread_id;
      // Remaining as a counter
      *(uint64_t*)&key[8] = k;
      *(uint64_t*)&key[0] = k;
      bool success = slist->Insert(key, (char *)&k);
      ASSERT_TRUE(success);
    }
  };

  static const uint32_t kThreads = 4;
  std::vector<std::thread *> threads;
  for (uint32_t i = 0; i < kThreads; ++i) {
    threads.push_back(new std::thread(insert, i, slist));
  }

  // Wait for all threads to finish
  for (auto &t : threads) {
    t->join();
    delete t;
  }

  // Read all keys back
  for (uint32_t i = 0; i < kThreads; ++i) {
    static const uint64_t kKeys = 100;
    for (uint64_t k = 0; k < kKeys; ++k) {
      char key[20];
      // Use the high-order bits for thread id
      *(uint32_t*)&key[16] = i;
      // Remaining as a counter
      *(uint64_t*)&key[8] = k;
      *(uint64_t*)&key[0] = k;
      uint64_t value = 0;
      bool found = slist->Search(key, (char *)&value);
      ASSERT_TRUE(found);
      ASSERT_EQ(value, k);
    }
  }
}

}  // namespace dbms_kernel

int main(int argc, char **argv) {
  ::google::InitGoogleLogging(argv[0]);
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
