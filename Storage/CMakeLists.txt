# DBMS - Database Management System
# Author - Rashed Hadi 
add_library(basefile basefile.cc)
add_library(buffermanager buffer_manager.cc)
add_library(file basefile.cc file.cc page.cc)
add_library(table table.cc)
target_link_libraries(basefile buffermanager logmanager)
target_link_libraries(table file logmanager)
target_link_libraries(buffermanager logmanager)
