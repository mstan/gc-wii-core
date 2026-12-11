// SPDX-License-Identifier: MIT
// Included in the adapted webgpu cache namespace. Dawn's size/data probes
// share one decoded memory value; callbacks never perform a database write.
namespace {
using DeviceBlob=std::vector<uint8_t>;
struct BlobEntry {std::shared_ptr<DeviceBlob> bytes;uint64_t used;};
struct BlobWrite {std::string key;std::shared_ptr<DeviceBlob> bytes;};
std::mutex blob_mutex;
std::condition_variable blob_ready;
std::unordered_map<std::string,BlobEntry> blob_memory;
std::deque<BlobWrite> blob_writes;
size_t blob_bytes{},blob_write_bytes{};
uint64_t blob_serial{},blob_memory_hits{},blob_sqlite_hits{},blob_misses{},blob_stores{},blob_dropped{},blob_persisted{};
bool blob_stop{},blob_prune{};
constexpr size_t BlobMemoryLimit=128u*1024u*1024u,BlobWriteLimit=64u*1024u*1024u,BlobEntries=8192;
void stop_blob_writer();
struct BlobThread {std::thread value;~BlobThread(){stop_blob_writer();}} blob_thread;

void remember_blob(const std::string& key,const std::shared_ptr<DeviceBlob>& bytes) {
    if(bytes->size()>BlobMemoryLimit)return;
    if(auto found=blob_memory.find(key);found!=blob_memory.end()) {
        blob_bytes-=found->second.bytes->size();blob_memory.erase(found);
    }
    while(!blob_memory.empty() && (blob_bytes+bytes->size()>BlobMemoryLimit || blob_memory.size()>=BlobEntries)) {
        auto oldest=std::min_element(blob_memory.begin(),blob_memory.end(),
            [](const auto& a,const auto& b){return a.second.used<b.second.used;});
        blob_bytes-=oldest->second.bytes->size();blob_memory.erase(oldest);
    }
    blob_memory.emplace(key,BlobEntry{bytes,++blob_serial});blob_bytes+=bytes->size();
}

std::shared_ptr<DeviceBlob> read_device_blob(const std::string& key) {
    std::lock_guard lock(cache_mutex);
    if(!cache_init())return {};
    struct Reset {~Reset(){sqlite3_reset(load_stmt);sqlite3_clear_bindings(load_stmt);}} reset;
    const auto hash=XXH128(key.data(),key.size(),0);
    if(sqlite3_bind_blob(load_stmt,1,&hash,sizeof(hash),SQLITE_TRANSIENT)!=SQLITE_OK)return {};
    std::shared_ptr<DeviceBlob> result;
    if(sqlite3_step(load_stmt)==SQLITE_ROW) {
        const auto size=sqlite3_column_int64(load_stmt,1);
        const auto stored=sqlite3_column_bytes(load_stmt,0);
        const auto* data=sqlite3_column_blob(load_stmt,0);
        if(size>=0 && uint64_t(size)<=BlobMemoryLimit && stored>=0 && (data || !stored)) {
            result=std::make_shared<DeviceBlob>(size_t(size));
            if(sqlite3_column_int(load_stmt,2)) {
#if defined(AURORA_CACHE_USE_ZSTD)
                const auto decoded=ZSTD_decompress(result->data(),result->size(),data,size_t(stored));
                if(ZSTD_isError(decoded) || decoded!=result->size())result.reset();
#else
                result.reset();
#endif
            } else if(size!=stored)result.reset();
            else if(size)std::memcpy(result->data(),data,size_t(size));
        }
    }
    if(result)cache_keys_used.push_back(hash);
    return result;
}

void device_blob_writer() {
    for(;;) {
        std::deque<BlobWrite> batch;bool prune=false;
        {
            std::unique_lock lock(blob_mutex);
            blob_ready.wait(lock,[]{return blob_stop || blob_prune || !blob_writes.empty();});
            if(blob_stop && !blob_prune && blob_writes.empty())return;
            batch.swap(blob_writes);blob_write_bytes=0;
            prune=blob_prune;blob_prune=false;
        }
        if(!batch.empty()) {
            size_t committed=0;
            try {
                std::lock_guard lock(cache_mutex);
                if(cache_init()) {
                    sqlite::Transaction transaction(db,Log,true);
                    if(transaction) {
                        size_t written=0;
                        for(const auto& write:batch) {
                            if(persist_device_blob(write.key.data(),write.key.size(),write.bytes->data(),write.bytes->size(),nullptr))++written;
                        }
                        transaction.commit();
                        if(!transaction)committed=written;
                    }
                }
            } catch(const std::exception& error) {
                Log.warn("Device cache batch was not saved: {}",error.what());
            } catch(...) {
                Log.warn("Device cache batch was not saved");
            }
            std::lock_guard lock(blob_mutex);
            blob_persisted+=committed;blob_dropped+=batch.size()-committed;
        }
        if(prune) {
            gcnllr::hitch::Span span(GCN_HITCH_CACHE_PRUNE);
            prune_device_blobs();
        }
    }
}
void ensure_blob_writer() {
    if(!blob_thread.value.joinable()) {blob_stop=false;blob_thread.value=std::thread(device_blob_writer);}
}
void stop_blob_writer() {
    {
        std::lock_guard lock(blob_mutex);blob_stop=true;
    }
    blob_ready.notify_all();
    if(blob_thread.value.joinable())blob_thread.value.join();
}
}

size_t load_from_cache(const void* key,size_t keySize,void* value,size_t valueSize,void*) {
    if(!key || keySize>4096)return 0;
    try {
        const std::string name(static_cast<const char*>(key),keySize);
        std::shared_ptr<DeviceBlob> bytes;
        {
            std::lock_guard lock(blob_mutex);
            if(auto found=blob_memory.find(name);found!=blob_memory.end()) {
                bytes=found->second.bytes;found->second.used=++blob_serial;++blob_memory_hits;
            }
        }
        if(!bytes) {
            bytes=read_device_blob(name);
            std::lock_guard lock(blob_mutex);
            if(bytes){++blob_sqlite_hits;remember_blob(name,bytes);}else ++blob_misses;
        }
        if(!bytes)return 0;
        if(value && valueSize==bytes->size() && valueSize)std::memcpy(value,bytes->data(),valueSize);
        return bytes->size();
    } catch(...) {return 0;}
}
void store_to_cache(const void* key,size_t keySize,const void* value,size_t valueSize,void*) {
    if(!key || keySize>4096 || (!value && valueSize) || valueSize>BlobMemoryLimit)return;
    try {
        std::string name(static_cast<const char*>(key),keySize);
        auto bytes=std::make_shared<DeviceBlob>(valueSize);
        if(valueSize)std::memcpy(bytes->data(),value,valueSize);
        {
            std::lock_guard lock(blob_mutex);++blob_stores;remember_blob(name,bytes);
            if(blob_write_bytes+valueSize>BlobWriteLimit || blob_writes.size()>=BlobEntries) {++blob_dropped;return;}
            blob_write_bytes+=valueSize;blob_writes.push_back({std::move(name),std::move(bytes)});
            ensure_blob_writer();
        }
        blob_ready.notify_one();
    } catch(...) {std::lock_guard lock(blob_mutex);++blob_dropped;}
}
void cache_prune() {
    std::lock_guard lock(blob_mutex);blob_prune=true;ensure_blob_writer();blob_ready.notify_one();
}
void cache_shutdown() {
    stop_blob_writer();
    Log.info("Device cache: memory_hits={} sqlite_hits={} misses={} stores={} persisted={} dropped={}",
        blob_memory_hits,blob_sqlite_hits,blob_misses,blob_stores,blob_persisted,blob_dropped);
    shutdown_device_blobs();
    std::lock_guard lock(blob_mutex);blob_memory.clear();blob_writes.clear();blob_bytes=blob_write_bytes=0;
    blob_memory_hits=blob_sqlite_hits=blob_misses=blob_stores=blob_dropped=blob_persisted=blob_serial=0;
}
