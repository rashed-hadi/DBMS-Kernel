// YASE: Yet Another Storage Engine
// Author: Rashed Hadi

#include "skiplist.h"

#include <random>

namespace yase {

SkipList::SkipList(uint32_t key_size, uint32_t payload_size) {
    // TODO: Your implementation
    this->key_size = key_size;
    this->payload_size = payload_size;
    this->height = 1;
    head.nlevels = SKIP_LIST_MAX_LEVEL;
    tail.nlevels = SKIP_LIST_MAX_LEVEL;

    // Initialize read-write lock at each level
    for (uint32_t i = 0; i < SKIP_LIST_MAX_LEVEL; i++) {
        if (pthread_rwlock_init(&latches[i], nullptr) != 0) {
            LOG(ERROR) << "Error initializing rwlock at level " << i;
        }
    }
    // initialize mutex for height modification
    if (pthread_mutex_init(&height_mutex, nullptr) != 0) {
        LOG(ERROR) << "Error initializing height mutex";
    }

    // assigning all the levels to empty skiplist
    for (uint32_t i = 0; i < SKIP_LIST_MAX_LEVEL; i++) {
        // head nodes's next pointers at all level point to tail
        head.next[i] = &tail;
        tail.next[i] = nullptr;
    }
}

SkipList::~SkipList() {
    // TODO: Your implementation
    // acquire write lock at all levels before modifications
    for (uint32_t i = 0; i < SKIP_LIST_MAX_LEVEL; i++) {
        pthread_rwlock_wrlock(&latches[i]);  // Lock before modifying
    }

    SkipListNode *node = head.next[0];
    while (node != &tail) {
        SkipListNode *next = node->next[0];
        LOG(ERROR) << "3.1";
        free(node);
        LOG(ERROR) << "3.2";
        node = next;
    }

    // releasing write locks and destroying them
    for (uint32_t i = 0; i < SKIP_LIST_MAX_LEVEL; i++) {
        pthread_rwlock_unlock(&latches[i]);   // Unlock before destruction
        pthread_rwlock_destroy(&latches[i]);  // Destroy lock
    }

    // destroying height mutex
    pthread_mutex_destroy(&height_mutex);
}

SkipListNode *SkipList::NewNode(uint32_t levels, const char *key,
                                const char *payload) {
    // TODO: Your implementation
    // in case the levels are larger tha maximum allowed or if its zero we
    // return nullptr
    if (levels > SKIP_LIST_MAX_LEVEL || levels == 0) {
        return nullptr;
    }

    if (key == nullptr) {
        return nullptr;
    }

    size_t node_size =
        sizeof(SkipListNode) + this->key_size + this->payload_size;
    SkipListNode *heap_pointer = (SkipListNode *)malloc(node_size);

    if (!heap_pointer) {
        // Handle memory allocation failure
        return nullptr;
    }

    // Initialize the SkipListNode struct manually since we are using malloc (no
    // constructor called)
    heap_pointer->nlevels = levels;
    heap_pointer->key_size = this->key_size;
    heap_pointer->payload_size = this->payload_size;

    // Initialize the next pointers to nullptr for all levels
    for (uint32_t i = 0; i < SKIP_LIST_MAX_LEVEL; i++) {
        heap_pointer->next[i] = nullptr;
    }

    // Copy the key and payload into the allocated memory at the correct
    // positions
    memcpy(heap_pointer->GetKey(), key, key_size);
    memcpy(heap_pointer->GetPayload(), payload, payload_size);
    // Return the pointer to the newly all
    return heap_pointer;
}

bool SkipList::Insert(const char *key, const char *payload) {
    // TODO: Your implementation
    if (key == nullptr) {
        return false;
    }

    SkipListNode *new_nodes[SKIP_LIST_MAX_LEVEL] = {
        nullptr};  // Initialize to nullptr
    SkipListNode *node = &head;

    // Generate a random level for the new node
    std::random_device rd;
    std::mt19937 gen(rd());
    std::uniform_int_distribution<int> dist(1, SKIP_LIST_MAX_LEVEL);
    uint32_t new_level = dist(gen);

    if (new_level > SKIP_LIST_MAX_LEVEL) {
        new_level = SKIP_LIST_MAX_LEVEL;
    }

    // Lock before modifying height
    pthread_mutex_lock(&height_mutex);

    // If the new level is greater than the current height, update the height
    if (new_level > height) {
        for (uint32_t i = height; i < new_level; i++) {
            new_nodes[i] = &head;
        }
        height = new_level;
    }

    // Unlock after updating height
    pthread_mutex_unlock(&height_mutex);

    // Acquire appropriate locks for each level
    for (uint32_t i = 0; i < SKIP_LIST_MAX_LEVEL; i++) {
        if (i < new_level) {
            // Exclusive lock for levels up to new_level
            pthread_rwlock_wrlock(&latches[i]);
        } else {
            pthread_rwlock_rdlock(&latches[i]);
        }
    }

    // Traverse from the highest level to the lowest level
    for (int i = height - 1; i >= 0; i--) {
        while (node->next[i] != &tail &&
               memcmp(node->next[i]->GetKey(), key, key_size) < 0) {
            node = node->next[i];
        }
        new_nodes[i] = node;
    }

    // Check if the key already exists at level 0
    node = node->next[0];
    if (node != &tail && memcmp(node->GetKey(), key, key_size) == 0) {
        // Key already exists, release all locks and return false
        for (uint32_t i = 0; i < SKIP_LIST_MAX_LEVEL; i++) {
            pthread_rwlock_unlock(&latches[i]);
        }
        return false;
    }

    // Create the new node
    node = NewNode(new_level, key, payload);
    if (!node) {
        // If node creation fails, release all locks and return false
        for (uint32_t i = 0; i < SKIP_LIST_MAX_LEVEL; i++) {
            // Release exclusive locks
            pthread_rwlock_unlock(&latches[i]);
        }
        return false;
    }

    // Insert the new node into the skip list
    for (uint32_t i = 0; i < new_level; i++) {
        node->next[i] = new_nodes[i]->next[i];
        new_nodes[i]->next[i] = node;
    }

    // Release all locks
    for (uint32_t i = 0; i < SKIP_LIST_MAX_LEVEL; i++) {
        // Release exclusive locks
        pthread_rwlock_unlock(&latches[i]);
    }
    return true;
}

bool SkipList::Search(const char *key, char *out_payload) {
    // TODO: Your implementation
    SkipListNode *node = &head;

    // Ensure key is not null
    if (key == nullptr) {
        return false;
    }

    // lock here
    for (uint32_t i = 0; i < SKIP_LIST_MAX_LEVEL; i++) {
        // Release exclusive locks
        pthread_rwlock_rdlock(&latches[i]);
    }

    // Start from the highest level and move down
    for (int i = height - 1; i >= 0; i--) {
        while (node->next[i] != &tail &&
               memcmp(node->next[i]->GetKey(), key, key_size) < 0) {
            node = node->next[i];
        }
    }

    // unlock here// Release all locks
    for (uint32_t i = 0; i < SKIP_LIST_MAX_LEVEL; i++) {
        // Release exclusive locks
        pthread_rwlock_unlock(&latches[i]);
    }

    // Move to the next node at level 0
    node = node->next[0];

    // Check if we found the key
    if (node != &tail && memcmp(node->GetKey(), key, key_size) == 0) {
        memcpy(out_payload, node->GetPayload(), payload_size);
        return true;
    }
    return false;
}

bool SkipList::Update(const char *key, const char *payload) {
    // TODO: Your implementation

    SkipListNode *node = &head;

    if (key == nullptr) {
        return false;
    }

    // Exclusive lock for all level
    for (int i = 0; i < SKIP_LIST_MAX_LEVEL; i++) {
        if (i == 0) {
            // Exclusive lock for level 0
            pthread_rwlock_wrlock(&latches[i]);
        } else {
            // Shared lock for higher levels since they are used for traversal
            // only
            pthread_rwlock_rdlock(&latches[i]);
        }
    }

    // Start from the highest level and move down
    for (int i = height - 1; i >= 0; i--) {
        // finding a node with a key greater than or equal to the target key
        while (node->next[i] != &tail &&
               memcmp(node->next[i]->GetKey(), key, key_size) < 0) {
            node = node->next[i];
        }
    }

    // Move to the node at level 0
    node = node->next[0];

    // Check if the node exists and matches the key
    if (node != &tail && memcmp(node->GetKey(), key, key_size) == 0) {
        // Update the payload
        memcpy(node->GetPayload(), payload, payload_size);

        // Release all locks after update completion
        for (uint32_t i = 0; i < SKIP_LIST_MAX_LEVEL; i++) {
            pthread_rwlock_unlock(&latches[i]);
        }
        return true;
    }

    // Key not found, release all locks
    for (uint32_t i = 0; i < SKIP_LIST_MAX_LEVEL; i++) {
        pthread_rwlock_unlock(&latches[i]);
    }

    return false;
}

bool SkipList::Delete(const char *key) {
    // TODO: Your implementation

    SkipListNode *new_nodes[SKIP_LIST_MAX_LEVEL];
    SkipListNode *node = &head;

    if (key == nullptr) {
        return false;
    }

    // Exclusive lock for all levels
    for (uint32_t i = 0; i < SKIP_LIST_MAX_LEVEL; i++) {
        pthread_rwlock_wrlock(&latches[i]);
    }

    // Start from the highest level and move down
    for (int i = height - 1; i >= 0; i--) {
        // finidng one node previous to the deleted
        while (node->next[i] != &tail &&
               memcmp(node->next[i]->GetKey(), key, key_size) < 0) {
            node = node->next[i];
        }
        new_nodes[i] = node;
    }

    // Move to the node at level 0
    node = node->next[0];

    // Check if the node exists and matches the key
    if (node == &tail || memcmp(node->GetKey(), key, key_size) != 0) {
        // Key does not exist, release all exclusive locks and return false
        for (uint32_t i = 0; i < SKIP_LIST_MAX_LEVEL; i++) {
            // Release exclusive locks
            pthread_rwlock_unlock(&latches[i]);
        }
        return false;
    }

    // Remove the node from all levels
    for (uint32_t i = 0; i < node->nlevels; i++) {
        new_nodes[i]->next[i] = node->next[i];
    }

    // Free the node
    LOG(ERROR) << "4.1";
    free(node);
    LOG(ERROR) << "4.2";

    // Release all exclusive locks
    for (uint32_t i = 0; i < SKIP_LIST_MAX_LEVEL; i++) {
        pthread_rwlock_unlock(&latches[i]);  // Release exclusive locks
    }

    // Lock before modifying height
    pthread_mutex_lock(&height_mutex);

    // Decrement height if necessary
    while (height > 1 && head.next[height - 1] == &tail) {
        height--;
    }

    // Unlock after updating height
    pthread_mutex_unlock(&height_mutex);

    // indicate successful deletion
    return true;
}

void SkipList::Scan(const char *start_key, uint32_t nkeys, bool inclusive,
                    std::vector<std::pair<char *, char *>> *out_records) {
    SkipListNode *node = &head;
    // TODO: Your implementation

    // check if invalid start key, so scan from beginning of skiplist
    if (start_key == nullptr) {
        node = head.next[0];
    } else {

        //lock
        for (uint32_t i = 0; i < SKIP_LIST_MAX_LEVEL; i++) {
          pthread_rwlock_rdlock(&latches[i]);
        }
        // Find the starting node, locking one level at a time
        for (int i = height - 1; i >= 0; i--) {
            // finding correct position
            while (node->next[i] != &tail &&
                   memcmp(node->next[i]->GetKey(), start_key, key_size) < 0) {
                node = node->next[i];
            }
        }

        // Release all exclusive locks
        for (uint32_t i = 0; i < SKIP_LIST_MAX_LEVEL; i++) {
            pthread_rwlock_unlock(&latches[i]);  // Release exclusive locks
        }

        // Move to level 0 where the scan starts
        node = node->next[0];

        // If inclusive is false skip the node with start_key
        if (!inclusive && node != &tail &&
            memcmp(node->GetKey(), start_key, key_size) == 0) {
            node = node->next[0];
        }
    }

    // Lock level 0 only during the critical section
    pthread_rwlock_rdlock(&latches[0]);

    // found correct place to start scan
    while (node != &tail && nkeys > 0) {

        // to store the copies of key and value
        char *copied_keys = (char *)malloc(key_size);
        char *copied_payload = (char *)malloc(payload_size);

        // memory allocation assertion
        if (!copied_keys || !copied_payload) {
            if (copied_keys) {
                LOG(ERROR) << "1.1";
                free(copied_keys);
                LOG(ERROR) << "1.2";
            }
            if (copied_payload) {
                LOG(ERROR) << "2.1";
                free(copied_payload);
                LOG(ERROR) << "2.2";
            }
            // Release level 0 lock before exiting
            pthread_rwlock_unlock(&latches[0]);
            return;
        }

        memcpy(copied_keys, node->GetKey(), key_size);
        memcpy(copied_payload, node->GetPayload(), payload_size);
        out_records->push_back(std::make_pair(copied_keys, copied_payload));
        node = node->next[0];
        // decreasing no.of keys left to scan
        nkeys--;
    }
    // Unlock level 0 immediately after copying
    pthread_rwlock_unlock(&latches[0]);
}
}  // namespace yase
