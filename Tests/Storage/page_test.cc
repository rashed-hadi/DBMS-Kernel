// DBMS - Database Management System
// Author - Rashed Hadi

#include <glog/logging.h>
#include <gtest/gtest.h>

#include <Storage/page.h>
#include <Include/types.h>

// Core CRUD correctness (Insert/Read/Delete/Update) is covered by the Table
// test suite. These tests target the lower-level mechanics that a Table-level
// failure cannot pinpoint: capacity formula, bit array, record count, slot reuse.

static const uint16_t kRecordSize = 8;
static const uint16_t kCap       = dbms_kernel::DataPage::GetCapacity(kRecordSize);
// DataPage has no PageId of its own; only GetSlotId() is used by its methods.
// kTestPid is a consistent dummy used to construct valid RIDs for all tests.
static const dbms_kernel::PageId kTestPid(1, 0);

// SetUp resets the shared page to a clean state before every test so that
// inserts, deletes, and bit-array changes from one test never bleed into the
// next. kTestPid is used as the base for all RIDs because DataPage only reads
// the slot portion of a RID — the file/page fields are irrelevant at this layer.
class DataPageTests : public ::testing::Test {
 protected:
  dbms_kernel::DataPage page{kRecordSize};

  void SetUp() override {
    page = dbms_kernel::DataPage(kRecordSize);
  }
};

// ------------
// Construction
// ------------

// All bytes in data[] are zero on a freshly constructed page
TEST_F(DataPageTests, InitDataZeroed) {
  for (size_t i = 0; i < sizeof(page.data); ++i) {
    ASSERT_EQ(page.data[i], 0) << "byte " << i << " is not zero";
  }
}

// -----------
// GetCapacity
// -----------

// Return value matches (PAGE_SIZE - 4) * 8 / (record_size * 8 + 1) exactly
TEST_F(DataPageTests, CapacityFormula) {
  uint16_t expected = (PAGE_SIZE - sizeof(uint16_t) * 2) * 8 / (kRecordSize * 8 + 1);
  ASSERT_EQ(kCap, expected);
}

// Larger record_size produces strictly smaller capacity
TEST_F(DataPageTests, CapacityVariesWithRecordSize) {
  uint16_t small_cap = dbms_kernel::DataPage::GetCapacity(4);
  uint16_t large_cap = dbms_kernel::DataPage::GetCapacity(64);
  ASSERT_GT(small_cap, large_cap);
}

// Inserting exactly GetCapacity() records succeeds; the next insert returns false
TEST_F(DataPageTests, CapacityMatchesInsertLimit) {
  uint64_t val = 0;
  uint32_t slot;
  for (uint16_t i = 0; i < kCap; ++i) {
    ASSERT_TRUE(page.Insert((char *)&val, slot));
  }
  ASSERT_FALSE(page.Insert((char *)&val, slot));
}

// ---------
// Bit Array
// ---------

// All slots report unoccupied on a fresh page
TEST_F(DataPageTests, SlotOccupiedEmpty) {
  for (uint16_t i = 0; i < kCap; ++i) {
    ASSERT_FALSE(page.SlotOccupied(i));
  }
}

// Inserted slot reports occupied
TEST_F(DataPageTests, SlotOccupiedAfterInsert) {
  uint64_t val = 42;
  uint32_t slot;
  ASSERT_TRUE(page.Insert((char *)&val, slot));
  ASSERT_TRUE(page.SlotOccupied(slot));
}

// Deleted slot reports unoccupied
TEST_F(DataPageTests, SlotOccupiedAfterDelete) {
  uint64_t val = 42;
  uint32_t slot;
  page.Insert((char *)&val, slot);
  dbms_kernel::RID rid(kTestPid, slot);
  page.Delete(rid);
  ASSERT_FALSE(page.SlotOccupied(slot));
}

// Setting/clearing slot N does not flip the bit of slot N-1 or N+1;
// tested across the byte boundary (slots 7 and 8 live in different bytes)
TEST_F(DataPageTests, BitIsolation) {
  uint64_t val = 0;
  uint32_t slot;
  // fill slots 0-8 to straddle the first byte boundary in the bit array
  for (int i = 0; i < 9; ++i) {
    page.Insert((char *)&val, slot);
  }
  // delete slot 8 (second byte), verify slot 7 (first byte) is unaffected
  dbms_kernel::RID rid8(kTestPid, 8);
  page.Delete(rid8);
  ASSERT_FALSE(page.SlotOccupied(8));
  ASSERT_TRUE(page.SlotOccupied(7));
  // delete slot 7, verify slot 6 is unaffected and slot 8 stays clear
  dbms_kernel::RID rid7(kTestPid, 7);
  page.Delete(rid7);
  ASSERT_FALSE(page.SlotOccupied(7));
  ASSERT_TRUE(page.SlotOccupied(6));
  ASSERT_FALSE(page.SlotOccupied(8));
}

// ------------
// Record Count
// ------------

// record_count increments by 1 on each successful insert
TEST_F(DataPageTests, InsertCountIncrement) {
  uint64_t val = 0;
  uint32_t slot;
  for (uint16_t i = 0; i < 5; ++i) {
    page.Insert((char *)&val, slot);
    ASSERT_EQ(page.GetRecordCount(), i + 1);
  }
}

// record_count decrements by 1 on each delete
TEST_F(DataPageTests, DeleteCountDecrement) {
  uint64_t val = 0;
  uint32_t slots[5];
  for (int i = 0; i < 5; ++i) {
    page.Insert((char *)&val, slots[i]);
  }
  for (int i = 0; i < 5; ++i) {
    dbms_kernel::RID rid(kTestPid, slots[i]);
    page.Delete(rid);
    ASSERT_EQ(page.GetRecordCount(), 4 - i);
  }
}

// record_count does not change after update
TEST_F(DataPageTests, UpdateCountUnchanged) {
  uint64_t val = 0;
  uint32_t slot;
  page.Insert((char *)&val, slot);
  uint16_t count_before = page.GetRecordCount();
  uint64_t new_val = 99;
  dbms_kernel::RID rid(kTestPid, slot);
  page.Update(rid, (char *)&new_val);
  ASSERT_EQ(page.GetRecordCount(), count_before);
}

// ----------
// Slot Reuse
// ----------

// After deleting slot 0, the next insert reclaims slot 0 not a higher slot
TEST_F(DataPageTests, InsertSlotReuse) {
  uint64_t val = 0;
  uint32_t slot0, slot1, slot2;
  page.Insert((char *)&val, slot0);
  page.Insert((char *)&val, slot1);
  page.Insert((char *)&val, slot2);
  // delete the first slot then insert; must reclaim slot0 not slot3
  dbms_kernel::RID rid(kTestPid, slot0);
  page.Delete(rid);
  uint32_t reused_slot;
  page.Insert((char *)&val, reused_slot);
  ASSERT_EQ(reused_slot, slot0);
}

// Updating slot N does not alter the bytes belonging to adjacent slots
TEST_F(DataPageTests, UpdateIsolation) {
  uint64_t a = 0xAAAAAAAAAAAAAAAA;
  uint64_t b = 0xBBBBBBBBBBBBBBBB;
  uint64_t c = 0xCCCCCCCCCCCCCCCC;
  uint32_t slot_a, slot_b, slot_c;
  page.Insert((char *)&a, slot_a);
  page.Insert((char *)&b, slot_b);
  page.Insert((char *)&c, slot_c);
  // update slot_b to a new value; slots a and c must be unchanged
  uint64_t new_b = 0xDDDDDDDDDDDDDDDD;
  dbms_kernel::RID rid_b(kTestPid, slot_b);
  page.Update(rid_b, (char *)&new_b);
  uint64_t out = 0;
  dbms_kernel::RID rid_a(kTestPid, slot_a);
  dbms_kernel::RID rid_c(kTestPid, slot_c);
  page.Read(rid_a, &out);
  ASSERT_EQ(out, a);
  page.Read(rid_c, &out);
  ASSERT_EQ(out, c);
}

// ----------------
// Mixed Operations
// ----------------

// Fill to capacity, delete all records, fill again; all slots reused and
// record_count is correct at each stage
TEST_F(DataPageTests, FillDeleteRefill) {
  uint64_t val = 0;
  uint32_t slots[kCap];
  // fill to capacity
  for (uint16_t i = 0; i < kCap; ++i) {
    ASSERT_TRUE(page.Insert((char *)&val, slots[i]));
  }
  ASSERT_EQ(page.GetRecordCount(), kCap);
  // delete all records
  for (uint16_t i = 0; i < kCap; ++i) {
    dbms_kernel::RID rid(kTestPid, slots[i]);
    ASSERT_TRUE(page.Delete(rid));
  }
  ASSERT_EQ(page.GetRecordCount(), 0);
  // refill — all inserts must succeed (slots reused, not capped out)
  for (uint16_t i = 0; i < kCap; ++i) {
    uint32_t new_slot;
    ASSERT_TRUE(page.Insert((char *)&val, new_slot));
  }
  ASSERT_EQ(page.GetRecordCount(), kCap);
  // one more insert must still fail
  uint32_t overflow_slot;
  ASSERT_FALSE(page.Insert((char *)&val, overflow_slot));
}

// Insert 5 records, update the middle one, delete the first, verify slot
// occupancy and record count at each step, then reinsert into the freed slot
TEST_F(DataPageTests, InsertUpdateDeleteCycle) {
  uint64_t vals[5] = {10, 20, 30, 40, 50};
  uint32_t slots[5];
  // insert all 5
  for (int i = 0; i < 5; ++i) {
    ASSERT_TRUE(page.Insert((char *)&vals[i], slots[i]));
    ASSERT_TRUE(page.SlotOccupied(slots[i]));
  }
  ASSERT_EQ(page.GetRecordCount(), 5);
  // update the middle record and read it back
  uint64_t updated = 999;
  dbms_kernel::RID rid2(kTestPid, slots[2]);
  ASSERT_TRUE(page.Update(rid2, (char *)&updated));
  uint64_t out = 0;
  page.Read(rid2, &out);
  ASSERT_EQ(out, updated);
  ASSERT_EQ(page.GetRecordCount(), 5);
  // delete the first record; slot must be free, count drops
  dbms_kernel::RID rid0(kTestPid, slots[0]);
  ASSERT_TRUE(page.Delete(rid0));
  ASSERT_FALSE(page.SlotOccupied(slots[0]));
  ASSERT_EQ(page.GetRecordCount(), 4);
  // reinsert into the freed slot; must reclaim slots[0]
  uint64_t new_val = 77;
  uint32_t reused;
  ASSERT_TRUE(page.Insert((char *)&new_val, reused));
  ASSERT_EQ(reused, slots[0]);
  ASSERT_TRUE(page.SlotOccupied(reused));
  ASSERT_EQ(page.GetRecordCount(), 5);
}

int main(int argc, char **argv) {
  ::google::InitGoogleLogging(argv[0]);
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
