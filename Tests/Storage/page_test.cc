// DBMS - Database Management System
// Author - Rashed Hadi

#include <glog/logging.h>
#include <gtest/gtest.h>
#include <Storage/page.h>

class PageTest: public ::testing::Test {
 protected:

};


int main(int argc, char **argv) {
  ::google::InitGoogleLogging(argv[0]);
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
