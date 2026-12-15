#include "../../game/guest.h"
#include <shlobj.h>

namespace native_gallery {
namespace fs = std::filesystem;
using bunker::jni::Host;
static fs::path storage;

static fs::path pictures() {
    wchar_t location[MAX_PATH]{};
    if(FAILED(SHGetFolderPathW(nullptr,CSIDL_MYPICTURES|CSIDL_FLAG_CREATE,nullptr,
                               SHGFP_TYPE_CURRENT,location)))return {};
    return location;
}

static bool validName(const std::wstring &name) {
    if(name.empty() || name.back()==L'.' || name.back()==L' ' ||
       name.find_first_of(L"<>:\"/\\|?*")!=name.npos)return false;
    for(wchar_t ch:name)if(ch<32)return false;
    const auto stem=name.substr(0,name.find(L'.'));
    for(auto reserved:{L"CON",L"PRN",L"AUX",L"NUL",L"CONIN$",L"CONOUT$"})
        if(!_wcsicmp(stem.c_str(),reserved))return false;
    return !(stem.size()==4 && (stem[3]>=L'1' && stem[3]<=L'9') &&
             (!_wcsnicmp(stem.c_str(),L"COM",3) || !_wcsnicmp(stem.c_str(),L"LPT",3)));
}

static fs::path saveImage(const fs::path &root,const fs::path &pictureFolder,
                          const std::wstring &guestPath,const std::wstring &album) {
    constexpr std::wstring_view prefix=L"/data/user/0/bunker/files/NGallery/";
    if(root.empty() || pictureFolder.empty() || guestPath.compare(0,prefix.size(),prefix) ||
       !validName(album))return {};
    const auto name=guestPath.substr(prefix.size());
    if(!validName(name))return {};
    const fs::path file(name);
    const auto extension=file.extension().wstring();
    if(_wcsicmp(extension.c_str(),L".png") && _wcsicmp(extension.c_str(),L".jpg") &&
       _wcsicmp(extension.c_str(),L".jpeg"))return {};

    const auto source=root/"files"/"NGallery"/file;
    const auto directory=pictureFolder/album;
    std::error_code error;
    fs::create_directories(directory,error);
    if(error)return {};
    static std::atomic<uint64_t> sequence{};
    fs::path pending;
    for(;;){
        const auto n=sequence.fetch_add(1,std::memory_order_relaxed);
        pending=directory/(L".nier-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(n)+L".tmp");
        if(CopyFileW(source.c_str(),pending.c_str(),TRUE))break;
        const auto code=GetLastError();
        if(code==ERROR_ALREADY_EXISTS || code==ERROR_FILE_EXISTS)continue;
        DeleteFileW(pending.c_str());
        return {};
    }
    // Publish a complete image. Two shots with the same timestamp each keep
    // their own copy, including when two game windows save at the same time.
    auto target=directory/file;
    for(unsigned index=1;;++index){
        if(MoveFileExW(pending.c_str(),target.c_str(),MOVEFILE_WRITE_THROUGH))return target;
        const auto code=GetLastError();
        if(code!=ERROR_ALREADY_EXISTS && code!=ERROR_FILE_EXISTS)break;
        target=directory/(file.stem().wstring()+L" ("+std::to_wstring(index)+L")"+extension);
    }
    DeleteFileW(pending.c_str());
    return {};
}

static void install(Host &host) {
    constexpr auto plugin="com/yasirkula/unity/NativeGallery";
    host.DefineClass(plugin,{},"java/lang/Object",true);
    host.DefineStaticIntMethod(plugin,"CheckPermission","(Landroid/content/Context;Z)I",
        [](addr_t,const Host::MethodArguments &args){return !args[1] && !pictures().empty() ? 1 : 0;});
    host.DefineStaticObjectMethod(plugin,"SaveMedia",
        "(Landroid/content/Context;ILjava/lang/String;Ljava/lang/String;)Ljava/lang/String;",
        [&host](addr_t,const Host::MethodArguments &args)->addr_t {
            if(args[1]!=1)return 0; // NativeGallery.MediaType.Image
            const auto source=host.StringValue(args[2]),album=host.StringValue(args[3]);
            if(!source || !album)return 0;
            const auto path=saveImage(storage,pictures(),fs::path(*source).native(),fs::path(*album).native());
            return path.empty() ? 0 : host.NewString(path.u16string());
        });
}

extern "C" Memory *GAME_SUB(853e2f88)(State &,addr_t,Memory *);
static Memory *requestPermission(State &s,addr_t pc,Memory *memory) {
    // Windows needs no Android permission dialog. Let SaveMedia perform the
    // write and deliver its success or failure through the game's callback.
    if(s.gpr.x30.qword!=GAME_PC(853e3650) || s.gpr.x0.dword!=1)
        return GAME_SUB(853e2f88)(s,pc,memory);
    s.gpr.x0.qword=1;
    s.gpr.pc.qword=s.gpr.x30.qword;
    return memory;
}
}
