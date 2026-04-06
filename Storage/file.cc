
#include "basefile.h"
#include "buffer_manager.h"
#include "page.h"

namespace yase {

File::File(std::string name, uint16_t record_size) {
    // 1. Initialize the structure as needed; in particular the directory
    // BaseFile should be named as
    //    "name.dir".
    // 2. The file's both BaseFiles should be registered using
    // BufferManager::RegisterFile.
    //
    // TODO: Your implementation
    // intialize data BaseFile, (this File)
    new (this) BaseFile(name);

    // Initialize the directory BaseFile
    new (&this->dir) BaseFile(name + ".dir");

    // Store the record size
    this->record_size = record_size;
    
    // Register both BaseFiles
    BufferManager::Get()->RegisterFile(this);
    BufferManager::Get()->RegisterFile(&dir);
}

File::~File() {
    // Nothing needed here
}

PageId File::AllocatePage() {
    // Notes:
    // 1 .Page access should be done through PinPage provided by the buffer
    // pool, for example:
    //
    //      auto *bm = BufferManager::Get();
    //      Page *p = bm->PinPage(page_id);
    //      ... access page p ...
    //
    //    You should not directly use LoadPage/FlushPage interfaces to access
    //    data pages in the File class; all accesses must go through the buffer
    //    manager. Basically this means to follow the following steps:
    //
    // 2. The "Page" structure represents a "page frame" in the buffer pool and
    // it
    //    can contain either a data page (DataPage) or a directory page
    //    (DirectoryPage). See the definition of Page in buffer_manager.h for
    //    details. See also page.h for definitions of DataPage and
    //    DirectoryPage.
    //
    // 3. A directory page just contains an array of directory entries, each of
    // which
    //    records the information about a data page. The n-th entry would
    //    correspond to the n-th data page (i.e., page number n - 1). You can
    //    locate the directory entry for a particular page by dividing page size
    //    by the number of entries per directory page. Functions implemented in
    //    table.cc use a similar approach, you may adapt the approach used
    //    there.
    //
    // 4. To use the buffer manager, you need to use BufferManager::Get() to
    // obtain the
    //    instance. See BufferManager class definition in buffermanager.h for
    //    details.
    //
    // TODO: Your implementation

    // get the buffer manager
    auto *bm = BufferManager::Get();

    // 2 cases:
    PageId scavenged_pid = ScavengePage();

    if (scavenged_pid.IsValid()) {
      // case one scaverger found
      //pin the data page
      Page *scavenged_data_page = bm->PinPage(scavenged_pid);
      if (scavenged_data_page == nullptr) {
        return PageId();
      }
      //lock the page
      scavenged_data_page->page_lock.lock();
      //format to data page
      DataPage *formatted_data_page = scavenged_data_page->GetDataPage();
      //update the data pages info for allocation
      formatted_data_page->record_size = this->record_size;
      formatted_data_page->record_count = 0;
      //set page to dirty and return
      scavenged_data_page->SetDirty(true);
      bm->UnpinPage(scavenged_data_page);   
      scavenged_data_page->page_lock.unlock();

      return scavenged_pid;

    } 
    else {
        // case two

        //create a new data page bc scavenge didnt get one
        PageId pid = this->CreatePage();
        if (!pid.IsValid()) {
            // handle error
            return PageId();
        }
        Page *new_page_frame = bm->PinPage(pid);
        if (new_page_frame == nullptr) {
            return PageId();
        }
        new_page_frame->page_lock.lock();
        DataPage *new_dp = new_page_frame->GetDataPage();
        //set record size of new data page
        new_dp->record_size = this->record_size;
        new_dp->record_count = 0;
        //set new dp to dirty
        new_page_frame->SetDirty(true);
        bm->UnpinPage(new_page_frame);
        new_page_frame->page_lock.unlock();

        //update the entry for this data page
        uint32_t dir_page_index = pid.GetPageNum() / (PAGE_SIZE / sizeof(DirectoryPage::Entry));

        //make sure that the data page exists
        while(dir_page_index >= this->dir.GetPageCount()){
            //create dir pages
            this->dir.CreatePage();
        }

        //get the dir pages pid
        PageId dir_page_id = PageId(this->dir.GetId(), dir_page_index);
        //pin the dir page
        Page *dir_page = bm->PinPage(dir_page_id);
        if (dir_page == nullptr) {
            return PageId();
        }
        //lock page
        dir_page->page_lock.lock();
        DirectoryPage *formated_dir_page = dir_page->GetDirPage();
        //calculate the offset of the entry for the dir page
        uint32_t entry_offset = pid.GetPageNum() % (PAGE_SIZE / sizeof(DirectoryPage::Entry));
        //set entry to used
        formated_dir_page->entries[entry_offset].created = true;
        formated_dir_page->entries[entry_offset].allocated = true;
        formated_dir_page->entries[entry_offset].free_slots = DataPage::GetCapacity(this->record_size);
        //set the dir page to dirty
        dir_page->SetDirty(true);
        //unpin the dir page
        bm->UnpinPage(dir_page);
        //unlock the page
        dir_page->page_lock.unlock();

        //return the pid of the data page
        return pid;
    }
    return PageId();
}

bool File::DeallocatePage(PageId data_pid) {
    // Mark the data page as deallocated in its corresponding directory page
    // entry

    // TODO: Your implementation
    if (!data_pid.IsValid()) {
        return false;
    }

    auto *bm = BufferManager::Get();

    //get the entry offset
    uint32_t dir_page_num = data_pid.GetPageNum() / (PAGE_SIZE / sizeof(DirectoryPage::Entry));
    uint32_t entry_position = data_pid.GetPageNum() % (PAGE_SIZE / sizeof(DirectoryPage::Entry));

    //check if this page has a dir page
    if (dir_page_num >= this->dir.GetPageCount()){
        //meaning that input it data page that does not have dir entry
        return false;
    }

    //get the dir page to updae its entry
    PageId dir_pid = PageId(this->dir.GetId(), dir_page_num);
    Page *dir_page = bm->PinPage(dir_pid);
    if (dir_page == nullptr) {
        return false;
    }
    //lock the page
    dir_page->page_lock.lock();
    DirectoryPage *formatted_dir_page = dir_page->GetDirPage();

    //check if already deallocated
    if (formatted_dir_page->entries[entry_position].allocated == false){
        //already deallocated so false
        //unlock and unpin
        bm->UnpinPage(dir_page);
        dir_page->page_lock.unlock();
        return false;
    }

    //update entry
    formatted_dir_page->entries[entry_position].allocated = false;   
    //set the page to dirty
    dir_page->SetDirty(true);
    //unlock and unpin
    bm->UnpinPage(dir_page);
    dir_page->page_lock.unlock();
    return true;
}

bool File::PageExists(PageId pid) {
    // Pin the directory page corresponding to the specifid page (pid) and check
    // whether the page is in the "allocated" state.
    // TODO: Your implementation
    if (!pid.IsValid()) {
        return false;
    }

    auto *bm = BufferManager::Get();

    //get the entry offset
    uint32_t dir_page_num = pid.GetPageNum() / (PAGE_SIZE / sizeof(DirectoryPage::Entry));
    uint32_t entry_position = pid.GetPageNum() % (PAGE_SIZE / sizeof(DirectoryPage::Entry));

    //check if this page has a dir page
    if (dir_page_num >= this->dir.GetPageCount()){
        //meaning that input it data page that does not have dir entry
        return false;
    }

    //get the dir page to updae its entry
    PageId dir_pid = PageId(this->dir.GetId(), dir_page_num);
    Page *dir_page = bm->PinPage(dir_pid);
    if (dir_page == nullptr) {
        return false;
    }
    //lock the page
    dir_page->page_lock.lock();
    DirectoryPage *formatted_dir_page = dir_page->GetDirPage();

    //check if exists to return true
    if (formatted_dir_page->entries[entry_position].allocated == true){
        //unlock and unpin
        bm->UnpinPage(dir_page);
        dir_page->page_lock.unlock();
        return true;
    }
    else{
        //unlock and unpin
        bm->UnpinPage(dir_page);
        dir_page->page_lock.unlock();
        return false;
    }
}

PageId File::ScavengePage() {
    // Loop over all directory pages, and for each page, check if any entry
    // represents a "created" but not "allocatd" page. If so, allocate and
    // initialize it.
    //
    // Return the page ID of the allocated data page; an invalid page ID should
    // be returned if no page is scavenged.
    // TODO: Your implementation

    auto *bm = BufferManager::Get();
  
    //look through all dir pages looking for created but not allocated page
    for (uint32_t i = 0; i < this->dir.GetPageCount(); i++){
        //pin the page
        PageId curr_dir_pid = PageId(this->dir.GetId(), i);
        Page *curr_dir_page = bm->PinPage(curr_dir_pid);
        if (curr_dir_page == nullptr) {
;            return PageId();
        }

        //lock the dir page
        curr_dir_page->page_lock.lock();
        //get dir page format
        DirectoryPage *formatted_dir_page = curr_dir_page->GetDirPage();

        //iterate the entries looking for scavengeable page
        for (uint32_t j = 0; j < (PAGE_SIZE / sizeof(DirectoryPage::Entry)); j++) {
            if (formatted_dir_page->entries[j].allocated == false && formatted_dir_page->entries[j].created == true){
                //found the slot

                //update entry information
                formatted_dir_page->entries[j].allocated = true;
                formatted_dir_page->entries[j].free_slots = DataPage::GetCapacity(this->record_size);
                //set the dir page to dirty
                curr_dir_page->SetDirty(true);
                //unpin the dir page
                bm->UnpinPage(curr_dir_page);
                //unlock dir page
                curr_dir_page->page_lock.unlock();

                //get the data page offset for the page we will use
                int data_page_offset = (i * (PAGE_SIZE / sizeof(DirectoryPage::Entry))) + j;
                //create the pid for the page we will use
                PageId scavanged_pid = PageId(this->GetId(), data_page_offset);
                //return the pid of the scavenged page
                return scavanged_pid;
            }
        }
        //didnt find scavenge so move to next dir page
        bm->UnpinPage(curr_dir_page);
        curr_dir_page->page_lock.unlock();
    }
    //if we didnt find it we return invalid pid
    return PageId();
}
}