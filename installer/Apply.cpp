#include "Apply.h"
#include "Probe.h"
#include <algorithm>

namespace setup {
DWORD Files::makeDir(const fs::path& p) { return CreateDirectoryW(p.c_str(),nullptr)?0:GetLastError(); }
DWORD Files::removeDir(const fs::path& p) { return RemoveDirectoryW(p.c_str())?0:GetLastError(); }
DWORD Files::write(const fs::path& p,const void* data,uint64_t size) {
    const auto file=CreateFileW(p.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,0,nullptr);
    if(file==INVALID_HANDLE_VALUE) return GetLastError();
    DWORD error=0;
    auto from=static_cast<const char*>(data);
    while(!error && size) {
        DWORD done{};
        const auto n=DWORD(std::min<uint64_t>(size,1<<20));
        if(!WriteFile(file,from,n,&done,nullptr) || !done) error=GetLastError();
        from+=done; size-=done;
    }
    if(!error && !FlushFileBuffers(file)) error=GetLastError();
    if(!CloseHandle(file) && !error) error=GetLastError();
    return error;
}
DWORD Files::move(const fs::path& from,const fs::path& to) {
    // Virus scanners open new files for a moment.
    for(int i=0;;++i) {
        if(MoveFileExW(from.c_str(),to.c_str(),MOVEFILE_WRITE_THROUGH)) return 0;
        const auto e=GetLastError();
        if(e!=ERROR_SHARING_VIOLATION || i==10) return e;
        Sleep(100);
    }
}
DWORD Files::remove(const fs::path& p) {
    SetFileAttributesW(p.c_str(),FILE_ATTRIBUTE_NORMAL);
    return DeleteFileW(p.c_str())?0:GetLastError();
}

namespace {
bool present(const fs::path& p) { return GetFileAttributesW(p.c_str())!=INVALID_FILE_ATTRIBUTES; }
bool missing(DWORD e) { return e==ERROR_FILE_NOT_FOUND || e==ERROR_PATH_NOT_FOUND; }
struct Step {
    enum class Type { MakeDir,RemoveDir,Move } type{};
    std::wstring path,to;
    std::string sha;
};
const std::wstring journalName=std::wstring(work)+L"\\journal.txt";
std::string journalText(const std::vector<Step>& steps) {
    std::string out="gw2vr-journal\t1\n";
    for(const auto& s:steps) {
        if(s.type==Step::Type::Move) out+="move\t"+s.sha+"\t"+utf8(s.path)+"\t"+utf8(s.to)+"\n";
        else out+=(s.type==Step::Type::MakeDir?"dir\t":"rmdir\t")+utf8(s.path)+"\n";
    }
    return out+"end\n";
}
// Only names setup itself uses may appear in a journal.
bool allowed(const std::wstring& path) {
    const auto p=lower(path),box=lower(work)+L"\\",old=lower(addons)+L"\\";
    if(ownPath(path) || p.compare(0,box.size(),box)==0) return true;
    for(const auto* s:slots) if(same(path,nextOf(s))) return true;
    const auto ends=[&](std::wstring_view e){return p.size()>e.size() && p.compare(p.size()-e.size(),e.size(),e)==0;};
    return p.compare(0,old.size(),old)==0 && p.find(L'\\',old.size())==p.npos && (ends(L".dll") || ends(L".nexus.disabled"));
}
std::optional<std::vector<Step>> readJournal(std::string_view text) {
    std::vector<Step> out;
    bool first=true;
    while(!text.empty()) {
        const auto end=text.find('\n');
        if(end==text.npos) return {};
        const auto line=text.substr(0,end);
        text.remove_prefix(end+1);
        if(first) { if(line!="gw2vr-journal\t1") return {}; first=false; continue; }
        if(line=="end") return text.empty()?std::optional(out):std::nullopt;
        std::vector<std::string_view> cell;
        for(size_t at=0;;) {
            const auto tab=line.find('\t',at);
            cell.push_back(line.substr(at,tab==line.npos?tab:tab-at));
            if(tab==line.npos) break;
            at=tab+1;
        }
        Step s;
        if(cell.size()==4 && cell[0]=="move" && cell[1].size()==64) {
            const auto from=relative(cell[2]),to=relative(cell[3]);
            if(!from || !to || !allowed(*from) || !allowed(*to)) return {};
            s={Step::Type::Move,*from,*to,std::string(cell[1])};
        } else if(cell.size()==2 && (cell[0]=="dir" || cell[0]=="rmdir")) {
            const auto dir=relative(cell[1]);
            if(!dir || !(same(*dir,addons) || same(*dir,home) || (ownPath(*dir) && dir->find(L'\\')!=dir->npos))) return {};
            s={cell[0]=="dir"?Step::Type::MakeDir:Step::Type::RemoveDir,*dir};
        } else return {};
        out.push_back(std::move(s));
    }
    return {};
}

bool inWork(const std::wstring& path) { return path.compare(0,std::size(work)-1,work)==0; }
void say(const Watch& w,const std::wstring& text) { if(w.log) w.log(text); }
// Compares names and contents, not how far the last run got.
void undo(const fs::path& root,const std::vector<Step>& steps,Files& files,const Watch& watch,Result& r) {
    for(auto s=steps.rbegin();s!=steps.rend();++s) {
        const auto path=root/s->path,to=root/s->to;
        DWORD e=0;
        switch(s->type) {
        case Step::Type::MakeDir:
            e=files.removeDir(path);
            if(missing(e) || e==ERROR_DIR_NOT_EMPTY) e=0;       // something else moved in, keep it
            break;
        case Step::Type::RemoveDir:
            if(!present(path)) e=files.makeDir(path);
            break;
        case Step::Type::Move:
            if(present(path)) continue;                          // not done yet
            if(!present(to)) {
                if(!inWork(s->path)) say(watch,L"Missing: "+s->path);
                continue;
            }
            // Someone replaced our new file since. It is not ours to take away.
            if(inWork(s->path) && hashFile(to)!=s->sha) { say(watch,L"Changed since, kept: "+s->to); continue; }
            e=files.move(to,path);
            break;
        }
        if(e) {
            say(watch,L"Could not undo "+s->path+L" (error "+std::to_wstring(e)+L")");
            r.stuck.push_back(s->type==Step::Type::Move?s->to:s->path);
            r.error=e;
        } else say(watch,L"Undone: "+s->path);
    }
}
// Leftovers here are copies of our own files. A file still open is retried next time.
DWORD clearWork(const fs::path& root,Files& files) {
    std::vector<fs::path> names;
    std::error_code e;
    for(fs::directory_iterator it(root/work,e),end;!e && it!=end;it.increment(e)) names.push_back(it->path());
    DWORD error=0;
    for(const auto& p:names) {
        const auto name=lower(p.filename().wstring());
        if(name.compare(0,4,L"new-")==0 || name.compare(0,4,L"old-")==0 || name==L"journal.new") {
            if(const auto x=files.remove(p)) error=x;
        }
    }
    if(!present(root/work)) return error;
    const auto x=files.removeDir(root/work);
    return x && !missing(x)?x:error;
}
}

Result recover(const fs::path& root,Files& files,const Watch& watch) {
    Result r;
    if(!present(root/work)) return r;
    // A redirected folder could point the clean-up anywhere.
    if(GetFileAttributesW((root/work).c_str())&FILE_ATTRIBUTE_REPARSE_POINT) return {NotRestored,ERROR_REPARSE,false,work,{work}};
    if(present(root/journalName)) {
        const auto text=readText(root/journalName);
        const auto steps=text?readJournal(*text):std::nullopt;
        if(!steps) return {NotRestored,ERROR_INVALID_DATA,false,journalName,{journalName}};
        say(watch,L"The last run was interrupted. Restoring the files.");
        undo(root,*steps,files,watch,r);
        if(r.stuck.empty()) if(const auto e=files.remove(root/journalName)) { r.error=e; r.stuck.push_back(journalName); }
        if(!r.stuck.empty()) { r.code=NotRestored; r.path=r.stuck[0]; return r; }
    }
    clearWork(root,files);
    return r;
}

Result apply(const fs::path& root,const Plan& plan,Files& files,const Watch& watch) {
    Result r;
    if(plan.ops.empty()) return r;
    const auto name=[&](const wchar_t* kind,size_t i){return std::wstring(work)+L"\\"+kind+std::to_wstring(i);};
    const auto fail=[&](int code,DWORD error,const std::wstring& path) {
        r.code=code; r.error=error; r.path=path;
        say(watch,L"Stopped at "+path+L" (error "+std::to_wstring(error)+L")");
    };
    const auto clean=[&] { if(const auto e=clearWork(root,files)) say(watch,L"Left "+std::wstring(work)+L" behind (error "+std::to_wstring(e)+L"). The next setup run removes it."); };

    std::vector<Step> steps;
    if(const auto e=files.makeDir(root/work)) { fail(Failed,e,work); return r; }
    // 1. Write all new files. The game folder's own files are still untouched.
    uint64_t total=1,done=0;
    for(const auto& op:plan.ops) total+=op.data?op.size:op.text.size();
    for(size_t i=0;i<plan.ops.size() && !r.code;++i) {
        const auto& op=plan.ops[i];
        if((op.type==Op::Type::Move || op.type==Op::Type::Drop) && op.sha.empty()) { fail(Failed,ERROR_FILE_INVALID,op.path); break; }
        switch(op.type) {
        case Op::Type::MakeDir: steps.push_back({Step::Type::MakeDir,op.path}); break;
        case Op::Type::RemoveDir: steps.push_back({Step::Type::RemoveDir,op.path}); break;
        case Op::Type::Move: steps.push_back({Step::Type::Move,op.path,op.to,op.sha}); break;
        case Op::Type::Drop: steps.push_back({Step::Type::Move,op.path,name(L"old-",i),op.sha}); break;
        case Op::Type::Put: {
            const void* data=op.data?op.data:op.text.data();
            const auto size=op.data?op.size:uint64_t(op.text.size());
            const auto sha=op.sha.empty()?sha256(data,size_t(size)):op.sha;
            const auto from=name(L"new-",i);
            if(watch.cancelled && watch.cancelled()) { fail(Cancelled,0,op.path); break; }
            const auto e=files.write(root/from,data,size);
            if(!e && hashFile(root/from)==sha) {
                steps.push_back({Step::Type::Move,from,op.path,sha});
                done+=size;
                if(watch.progress) watch.progress(int(80*done/total));
                break;
            }
            r.blockedFile=!e || e==ERROR_VIRUS_INFECTED || e==ERROR_VIRUS_DELETED;
            fail(Failed,e,op.path);
            break;
        }
        }
    }
    // 2. Note every rename, then check one last time that nobody uses the files.
    if(!r.code) {
        const auto text=journalText(steps);
        auto e=files.write(root/work/L"journal.new",text.data(),text.size());
        if(!e && watch.running && watch.running()) { clean(); fail(GameRunning,0,L"Gw2-64.exe"); return r; }
        if(!e && watch.cancelled && watch.cancelled()) { clean(); fail(Cancelled,0,L""); return r; }
        if(!e) e=files.move(root/work/L"journal.new",root/journalName);
        if(e) fail(Failed,e,journalName);
    }
    if(r.code) { clean(); return r; }
    // 3. Rename. From here on it is all or nothing.
    for(size_t i=0;i<steps.size() && !r.code;++i) {
        const auto& s=steps[i];
        DWORD e=0;
        if(s.type==Step::Type::MakeDir) e=files.makeDir(root/s.path);
        else if(s.type==Step::Type::RemoveDir) {
            // An empty folder that is open somewhere is no reason to stop.
            if(const auto x=files.removeDir(root/s.path)) { say(watch,L"Kept folder "+s.path+L" (error "+std::to_wstring(x)+L")"); continue; }
        } else {
            const auto now=hashFile(root/s.path);
            if(now!=s.sha) { r.blockedFile=inWork(s.path); e=ERROR_FILE_INVALID; }
            else e=files.move(root/s.path,root/s.to);
        }
        if(e) fail(Failed,e,s.type==Step::Type::Move && inWork(s.path)?s.to:s.path);
        else {
            say(watch,s.type==Step::Type::Move?s.path+L" -> "+s.to:(s.type==Step::Type::MakeDir?L"Created ":L"Removed ")+s.path);
            if(watch.progress) watch.progress(80+int(18*(i+1)/steps.size()));
        }
    }
    // 4. Trust nothing: read the new files back in their final place.
    for(size_t i=0;i<steps.size() && !r.code;++i)
        if(steps[i].type==Step::Type::Move && inWork(steps[i].path) && hashFile(root/steps[i].to)!=steps[i].sha) {
            r.blockedFile=true;
            fail(Failed,ERROR_FILE_INVALID,steps[i].to);
        }
    // Removing the journal is the moment the change becomes final.
    if(!r.code) if(const auto e=files.remove(root/journalName)) fail(Failed,e,journalName);
    if(r.code) {
        const auto cause=r;
        undo(root,steps,files,watch,r);
        if(r.stuck.empty() && present(root/journalName)) if(const auto e=files.remove(root/journalName)) { r.stuck.push_back(journalName); r.error=e; }
        if(!r.stuck.empty()) { r.code=NotRestored; return r; }
        r=cause;
    }
    clean();
    if(watch.progress && !r.code) watch.progress(100);
    return r;
}
}
