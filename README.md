
# DBMS - Database Management System
Welcome to Rashed Hadi's DBMS!

## Build

```bash
mkdir build && cd build
cmake .. -DCMAKE_BUILD_TYPE=Debug or Release or RelWithDebInfo.
make -jN
```

## Testing

All tests use Google Test and are documented in `test_coverage.txt` at the project root, which lists every test suite with it's design decisions, scope, and test coverage.

### Run all tests

```bash
cd build && make test
```

`make test` runs every test suite once, and also runs a stress pass for each binary that has concurrent tests (5 repetitions, shuffled order) to catch non-deterministic race conditions.

### Run a specific test suite

```bash
cd build && make buffer_manager_test && ./Tests/Storage/buffer_manager_test
cd build && make table_test && ./Tests/Storage/table_test
cd build && make basefile_test && ./Tests/Storage/basefile_test
cd build && make file_test && ./Tests/Storage/file_test
cd build && make page_test && ./Tests/Storage/page_test
cd build && make lock_manager_test && ./Tests/Lock/lock_manager_test
cd build && make log_manager_test && ./Tests/Log/log_manager_test
cd build && make skiplist_test && ./Tests/Index/skiplist_test
```

### Run a single test by name

```bash
./Tests/Storage/buffer_manager_test --gtest_filter=BufferManagerTests.Evict
./Tests/Storage/table_test --gtest_filter=TableTests.ConcurrentInsert
```
