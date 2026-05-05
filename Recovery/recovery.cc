// DBMS - Database Management System
// Author - Rashed Hadi

#include "Recovery/recovery.h"

namespace yase {

RecoveryManager *RecoveryManager::instance = nullptr;

RecoveryManager::RecoveryManager() {}

RecoveryManager::~RecoveryManager() {}

void RecoveryManager::Analyze() {}

void RecoveryManager::Redo() {}

void RecoveryManager::Undo() {}

}  // namespace yase
