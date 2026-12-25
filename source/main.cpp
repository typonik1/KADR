#include <windows.h>
#include <windowsx.h>
#include <commdlg.h>
#include <cmath>
#include <commctrl.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <gdiplus.h>
#include <filesystem>
#include <memory>
#include <utility>
#include <vector>
#include <cstring>
#include <cwchar>
#include <cwctype>
#include <exception>
#include "core.hpp"
#include "effects.hpp"
Effects fx; std::wstring fxName;
struct Surface {BYTE* data; int w,h,stride;};

namespace fs=std::filesystem;
constexpr wchar_t title[]=L"Кадр by Nik";
constexpr wchar_t settingsKey[]=L"Software\\Kadr.ScreenCapture";
constexpr wchar_t runKey[]=L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr UINT trayEvent=WM_APP+1, captureMsg=WM_APP+2, settingsMsg=WM_APP+3;
struct LegacySettings {
    DWORD version=1;
    DWORD hotkey=MAKEWORD(VK_F8,HOTKEYF_CONTROL|HOTKEYF_SHIFT);
    DWORD ratio=0, destination=0, format=0;
    wchar_t folder[4096]{};
};
struct Settings : LegacySettings {
    wchar_t baseName[225]{};
};
Settings prefs;
std::wstring dialogFolder;
HINSTANCE instance;
HWND host,overlay,dialog,activePopup;
UINT explorerRestart;
NOTIFYICONDATAW tray{};
int hotId=1;
bool registered=false;
HBITMAP frozen;
HDC frozenDC;
HGDIOBJ previousBitmap;
BYTE* pixels;
int screenW,screenH,originX,originY;
POINT anchor;
Box box{};
bool dragging=false;
const wchar_t* ratioNames[]={L"Свободное",L"16:9",L"1:1",L"4:3",L"3:4",L"9:16"};
static_assert(std::size(ratioNames)==ratios.size());
const wchar_t* formats[]={L"PNG",L"JPG",L"PDF"};

HWND modalOwner(){return activePopup?activePopup:(dialog?dialog:(overlay?overlay:host));}
void alert(const std::wstring& msg) { MessageBoxW(modalOwner(),msg.c_str(),title,MB_OK|MB_ICONWARNING|MB_SETFOREGROUND); }
void systemError(const wchar_t* what,DWORD code) {
    wchar_t detail[512]{};
    FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM|FORMAT_MESSAGE_IGNORE_INSERTS,nullptr,code,0,detail,512,nullptr);
    alert(std::wstring(what)+L" ("+std::to_wstring(code)+L"). "+detail);
}
std::wstring exePath(){
    std::wstring s(32768,0); DWORD n=GetModuleFileNameW(nullptr,s.data(),DWORD(s.size()));
    s.resize(n); return s;
}
LONG savePrefs(const Settings& s){return RegSetKeyValueW(HKEY_CURRENT_USER,settingsKey,L"SettingsV2",REG_BINARY,&s,sizeof(s));}
// "The hotkey opens with the last area already selected". Kept as its own registry value, because
// Settings is stored as one binary block whose size must stay the same for older saved settings.
bool hotkeyLastArea=false;
bool loadHotkeyLastArea(){
    DWORD on=0,size=sizeof(on);
    return RegGetValueW(HKEY_CURRENT_USER,settingsKey,L"HotkeyLastArea",RRF_RT_REG_DWORD,nullptr,&on,&size)==ERROR_SUCCESS&&on;
}
LONG saveHotkeyLastArea(bool enabled){
    DWORD on=enabled;return RegSetKeyValueW(HKEY_CURRENT_USER,settingsKey,L"HotkeyLastArea",REG_DWORD,&on,sizeof(on));
}
bool validBaseName(const std::wstring& name){
    if(name.empty())return true;
    if(name.back()==L'.'||name.back()==L' '||name.find_first_of(L"<>:\"/\\|?*")!=std::wstring::npos)return false;
    for(auto c:name)if(c<32)return false;
    auto stem=name.substr(0,name.find(L'.'));
    while(!stem.empty()&&stem.back()==L' ')stem.pop_back();
    CharUpperBuffW(stem.data(),DWORD(stem.size()));
    if(stem==L"CON"||stem==L"PRN"||stem==L"AUX"||stem==L"NUL"||stem==L"CONIN$"||stem==L"CONOUT$")return false;
    return !(stem.size()==4&&(stem.substr(0,3)==L"COM"||stem.substr(0,3)==L"LPT")&&
             std::wstring(L"123456789¹²³").find(stem[3])!=std::wstring::npos);
}
bool validSettings(const LegacySettings& s){
    return s.version==1&&s.folder[4095]==0&&s.ratio<ratios.size()&&s.destination<2&&s.format<3&&LOBYTE(s.hotkey);
}
bool loadPrefs(){
    Settings s;DWORD n=sizeof(s);
    if(RegGetValueW(HKEY_CURRENT_USER,settingsKey,L"SettingsV2",RRF_RT_REG_BINARY,nullptr,&s,&n)==ERROR_SUCCESS&&
       n==sizeof(s)&&validSettings(s)&&s.baseName[224]==0&&validBaseName(s.baseName)){prefs=s;return true;}
    LegacySettings old;n=sizeof(old);
    if(RegGetValueW(HKEY_CURRENT_USER,settingsKey,L"SettingsV1",RRF_RT_REG_BINARY,nullptr,&old,&n)==ERROR_SUCCESS&&
       n==sizeof(old)&&validSettings(old)){static_cast<LegacySettings&>(prefs)=old;return true;}
    PWSTR p=nullptr;
    if(SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Pictures,0,nullptr,&p))){
        auto folder=fs::path(p)/L"Кадр"; CoTaskMemFree(p);
        if(folder.native().size()<4096) wcscpy_s(prefs.folder,folder.c_str());
    }
    return false;
}
bool autoStart(){
    wchar_t value[32768];DWORD n=sizeof(value);
    return RegGetValueW(HKEY_CURRENT_USER,runKey,L"Kadr.ScreenCapture",RRF_RT_REG_SZ,nullptr,value,&n)==ERROR_SUCCESS;
}
LONG setAuto(bool on){
    if(!on){
        LONG r=RegDeleteKeyValueW(HKEY_CURRENT_USER,runKey,L"Kadr.ScreenCapture");
        return r==ERROR_FILE_NOT_FOUND?ERROR_SUCCESS:r;
    }
    auto cmd=L"\""+exePath()+L"\"";
    return RegSetKeyValueW(HKEY_CURRENT_USER,runKey,L"Kadr.ScreenCapture",REG_SZ,cmd.c_str(),DWORD((cmd.size()+1)*sizeof(wchar_t)));
}
bool bindKey(DWORD key,int id){
    BYTE f=HIBYTE(key);UINT m=MOD_NOREPEAT;
    if(f&HOTKEYF_CONTROL)m|=MOD_CONTROL;
    if(f&HOTKEYF_SHIFT)m|=MOD_SHIFT;
    if(f&HOTKEYF_ALT)m|=MOD_ALT;
    return RegisterHotKey(host,id,m,LOBYTE(key))!=0;
}
template<size_t N> void fillCombo(HWND d,int id,const wchar_t* const (&items)[N],int selected){
    for(auto s:items)SendDlgItemMessageW(d,id,CB_ADDSTRING,0,(LPARAM)s);
    SendDlgItemMessageW(d,id,CB_SETCURSEL,selected,0);
}
void chooseFolder(HWND d){
    IFileDialog* picker=nullptr;
    HRESULT hr=CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&picker));
    if(FAILED(hr)){systemError(L"Не удалось открыть выбор папки",hr);return;}
    DWORD flags=0;hr=picker->GetOptions(&flags);
    if(SUCCEEDED(hr))hr=picker->SetOptions(flags|FOS_PICKFOLDERS|FOS_FORCEFILESYSTEM);
    if(SUCCEEDED(hr))hr=picker->Show(d);
    IShellItem* item=nullptr;
    if(SUCCEEDED(hr))hr=picker->GetResult(&item);
    if(item){
        PWSTR path=nullptr;hr=item->GetDisplayName(SIGDN_FILESYSPATH,&path);
        if(SUCCEEDED(hr)){dialogFolder=path;SetDlgItemTextW(d,106,path);CoTaskMemFree(path);}
        item->Release();
    }
    picker->Release();
    if(FAILED(hr)&&hr!=HRESULT_FROM_WIN32(ERROR_CANCELLED))systemError(L"Ошибка выбора папки",hr);
}
INT_PTR CALLBACK settingsProc(HWND d,UINT msg,WPARAM wp,LPARAM){
    if(msg==WM_INITDIALOG){
        dialog=d;dialogFolder=prefs.folder;
        SendDlgItemMessageW(d,101,HKM_SETHOTKEY,prefs.hotkey,0);
        fillCombo(d,102,ratioNames,prefs.ratio);
        const wchar_t* targets[]={L"Копировать в буфер",L"Сохранить в папку"};
        fillCombo(d,103,targets,prefs.destination);fillCombo(d,104,formats,prefs.format);
        SendDlgItemMessageW(d,108,EM_SETLIMITTEXT,224,0);SetDlgItemTextW(d,108,prefs.baseName);
        SetDlgItemTextW(d,106,prefs.folder);CheckDlgButton(d,107,autoStart()?BST_CHECKED:BST_UNCHECKED);
        CheckDlgButton(d,109,hotkeyLastArea?BST_CHECKED:BST_UNCHECKED);return TRUE;
    }
    if(msg==WM_CLOSE||(msg==WM_COMMAND&&LOWORD(wp)==IDCANCEL)){EndDialog(d,0);return TRUE;}
    if(msg!=WM_COMMAND)return FALSE;
    if(LOWORD(wp)==105){chooseFolder(d);return TRUE;}
    if(LOWORD(wp)!=IDOK)return FALSE;
    Settings s=prefs;
    GetDlgItemTextW(d,108,s.baseName,int(std::size(s.baseName)));
    if(!validBaseName(s.baseName)){alert(L"Укажите допустимое имя файла Windows без пути, точки или пробела в конце.");SetFocus(GetDlgItem(d,108));return TRUE;}
    s.hotkey=DWORD(SendDlgItemMessageW(d,101,HKM_GETHOTKEY,0,0));
    if(!LOBYTE(s.hotkey)){alert(L"Укажите горячую клавишу.");return TRUE;}
    s.ratio=DWORD(SendDlgItemMessageW(d,102,CB_GETCURSEL,0,0));
    s.destination=DWORD(SendDlgItemMessageW(d,103,CB_GETCURSEL,0,0));
    s.format=DWORD(SendDlgItemMessageW(d,104,CB_GETCURSEL,0,0));
    if(dialogFolder.size()>=4096||(s.destination&&dialogFolder.empty())){alert(L"Выберите папку для сохранения.");return TRUE;}
    wcscpy_s(s.folder,dialogFolder.c_str());
    bool changeKey=!registered||s.hotkey!=prefs.hotkey;int newId=3-hotId;
    if(changeKey&&!bindKey(s.hotkey,newId)){systemError(L"Клавиша недоступна. Выберите другую",GetLastError());return TRUE;}
    bool oldAuto=autoStart(), nextAuto=IsDlgButtonChecked(d,107)==BST_CHECKED;
    LONG err=setAuto(nextAuto);
    if(err==ERROR_SUCCESS){
        err=savePrefs(s);
        if(err!=ERROR_SUCCESS&&nextAuto!=oldAuto)setAuto(oldAuto);
    }
    if(err!=ERROR_SUCCESS){if(changeKey)UnregisterHotKey(host,newId);systemError(L"Ошибка сохранения настроек",err);return TRUE;}
    if(changeKey){if(registered)UnregisterHotKey(host,hotId);hotId=newId;registered=true;}
    prefs=s;
    bool nextLastArea=IsDlgButtonChecked(d,109)==BST_CHECKED;
    if(nextLastArea!=hotkeyLastArea){
        // Applies at once; if the registry refuses the value, it only lasts until the program is closed.
        hotkeyLastArea=nextLastArea;err=saveHotkeyLastArea(nextLastArea);
        if(err!=ERROR_SUCCESS)systemError(L"Не удалось запомнить настройку последней области",err);
    }
    EndDialog(d,1);return TRUE;
}
void releaseFrame(){
    if(frozenDC&&previousBitmap)SelectObject(frozenDC,previousBitmap);
    if(frozenDC)DeleteDC(frozenDC);
    if(frozen)DeleteObject(frozen);
    frozenDC=nullptr;frozen=nullptr;previousBitmap=nullptr;pixels=nullptr;
}
BITMAPINFO bitmapInfo(int w,int h){
    BITMAPINFO b{};auto& i=b.bmiHeader;i.biSize=sizeof(i);i.biWidth=w;i.biHeight=-h;
    i.biPlanes=1;i.biBitCount=32;i.biCompression=BI_RGB;return b;
}
bool copyBox(Surface s){
    size_t row=size_t(s.w)*4,total=row*s.h;
    HGLOBAL mem=GlobalAlloc(GMEM_MOVEABLE,sizeof(BITMAPINFOHEADER)+total);
    if(!mem){alert(L"Недостаточно памяти для снимка.");return false;}
    auto* data=(BYTE*)GlobalLock(mem);
    if(!data){GlobalFree(mem);alert(L"Не удалось подготовить буфер обмена.");return false;}
    auto info=bitmapInfo(s.w,s.h);info.bmiHeader.biHeight=s.h;std::memcpy(data,&info.bmiHeader,sizeof(BITMAPINFOHEADER));
    data+=sizeof(BITMAPINFOHEADER);
    for(int y=0;y<s.h;y++)std::memcpy(data+(s.h-1-y)*row,s.data+size_t(y)*s.stride,row);
    GlobalUnlock(mem);
    bool opened=false;
    for(int i=0;i<8&&!opened;i++){opened=OpenClipboard(host)!=0;if(!opened)Sleep(15);}
    bool ok=opened&&EmptyClipboard()&&SetClipboardData(CF_DIB,mem);
    DWORD err=GetLastError();if(opened)CloseClipboard();
    if(!ok){GlobalFree(mem);systemError(L"Не удалось скопировать снимок",err);}
    return ok;
}
bool copyText(const std::wstring& text){
    size_t cb=(text.size()+1)*sizeof(wchar_t);
    HGLOBAL mem=GlobalAlloc(GMEM_MOVEABLE,cb);
    if(!mem)return false;
    void* dst=GlobalLock(mem);
    if(!dst){GlobalFree(mem);return false;}
    std::memcpy(dst,text.c_str(),cb);GlobalUnlock(mem);
    bool opened=false;
    for(int i=0;i<8&&!opened;i++){opened=OpenClipboard(host)!=0;if(!opened)Sleep(15);}
    bool ok=opened&&EmptyClipboard()&&SetClipboardData(CF_UNICODETEXT,mem);
    if(opened)CloseClipboard();
    if(!ok)GlobalFree(mem);
    return ok;
}
bool encodeImage(std::string& bytes,DWORD format,Surface s){
    // PNG and PDF are lossless; only JPG goes through the JPEG codec.
    bool png=format!=1;
    UINT count=0,size=0;
    if(Gdiplus::GetImageEncodersSize(&count,&size)!=Gdiplus::Ok||!size)return false;
    std::vector<BYTE> storage(size);
    auto codecs=reinterpret_cast<Gdiplus::ImageCodecInfo*>(storage.data());
    if(Gdiplus::GetImageEncoders(count,size,codecs)!=Gdiplus::Ok)return false;
    auto end=codecs+count;
    auto codec=std::find_if(codecs,end,[&](auto& c){return wcscmp(c.MimeType,png?L"image/png":L"image/jpeg")==0;});
    if(codec==end)return false;
    // A PDF page embeds 8-bit RGB PNG rows, so its encoder gets a 24-bit copy to produce exactly that.
    std::vector<BYTE> packed;BYTE* data=s.data;int stride=s.stride;Gdiplus::PixelFormat pixelFormat=PixelFormat32bppRGB;
    if(format==2){
        stride=(s.w*3+3)&~3;packed.resize(size_t(stride)*s.h);
        for(int y=0;y<s.h;y++){
            auto in=s.data+size_t(y)*s.stride;auto out=packed.data()+size_t(y)*stride;
            for(int x=0;x<s.w;x++){out[3*x]=in[4*x];out[3*x+1]=in[4*x+1];out[3*x+2]=in[4*x+2];}
        }
        data=packed.data();pixelFormat=PixelFormat24bppRGB;
    }
    Gdiplus::Bitmap image(s.w,s.h,stride,pixelFormat,data);
    IStream* stream=nullptr;
    if(FAILED(CreateStreamOnHGlobal(nullptr,TRUE,&stream)))return false;
    auto owner=std::unique_ptr<IStream,void(*)(IStream*)>(stream,[](IStream* s){s->Release();});
    ULONG quality=fx.quality;
    Gdiplus::EncoderParameters params{};params.Count=1;
    params.Parameter[0]={Gdiplus::EncoderQuality,1,Gdiplus::EncoderParameterValueTypeLong,&quality};
    if(image.Save(stream,&codec->Clsid,png?nullptr:&params)!=Gdiplus::Ok)return false;
    STATSTG stat{};HGLOBAL handle{};
    if(FAILED(stream->Stat(&stat,STATFLAG_NONAME))||FAILED(GetHGlobalFromStream(stream,&handle)))return false;
    if(stat.cbSize.HighPart||!stat.cbSize.LowPart)return false;
    bytes.resize(stat.cbSize.LowPart);void* src=GlobalLock(handle);if(!src)return false;
    std::memcpy(bytes.data(),src,bytes.size());GlobalUnlock(handle);
    if(format==2){
        auto rows=pngIdat(bytes,s.w,s.h);bool pngRows=!rows.empty();
        if(!pngRows){
            // Unexpected PNG layout: store the plain rows instead. Still lossless, only larger.
            std::string plain(size_t(s.w)*3*s.h,char(0));
            for(int y=0;y<s.h;y++){
                auto in=s.data+size_t(y)*s.stride;auto out=reinterpret_cast<BYTE*>(plain.data())+size_t(y)*s.w*3;
                for(int x=0;x<s.w;x++){out[3*x]=in[4*x+2];out[3*x+1]=in[4*x+1];out[3*x+2]=in[4*x];}
            }
            rows=zlibStored(reinterpret_cast<const unsigned char*>(plain.data()),plain.size());
        }
        bytes=makePdf(rows,s.w,s.h,pngRows);
    }
    return true;
}
// Running out of memory on a huge frame fails this save instead of closing the program.
bool encode(std::string& bytes,DWORD format,Surface s){
    try{return encodeImage(bytes,format,s);}catch(const std::exception&){return false;}
}
fs::path saveBox(DWORD format,Surface surface){
    std::error_code ec;fs::path dir=prefs.folder;
    fs::create_directories(dir,ec);
    if(ec){systemError(L"Не удалось открыть папку снимков",ec.value());return {};}
    std::string bytes;
    if(!encode(bytes,format,surface)){alert(L"Не удалось закодировать изображение.");return {};}
    SYSTEMTIME t;GetLocalTime(&t);wchar_t stamp[80];
    swprintf_s(stamp,L"Кадр_%04u-%02u-%02u_%02u-%02u-%02u-%03u",t.wYear,t.wMonth,t.wDay,t.wHour,t.wMinute,t.wSecond,t.wMilliseconds);
    const wchar_t* ext[]={L".png",L".jpg",L".pdf"};
    HANDLE f=INVALID_HANDLE_VALUE;fs::path path;
    for(unsigned i=0;;++i){
        std::wstring name=prefs.baseName[0]?prefs.baseName:stamp;
        if(i)name+=prefs.baseName[0]?L"("+std::to_wstring(i)+L")":L"_"+std::to_wstring(i);
        path=dir/(name+ext[format]);
        f=CreateFileW(path.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(f!=INVALID_HANDLE_VALUE)break;
        DWORD err=GetLastError();if(err!=ERROR_FILE_EXISTS){systemError(L"Не удалось создать файл",err);return {};}
    }
    DWORD n=0;bool ok=bytes.size()<=MAXDWORD&&WriteFile(f,bytes.data(),DWORD(bytes.size()),&n,nullptr)&&n==bytes.size();
    DWORD err=ok?0:GetLastError();if(!CloseHandle(f)&&ok){err=GetLastError();ok=false;}
    if(!ok){DeleteFileW(path.c_str());systemError(L"Ошибка записи снимка",err?err:ERROR_WRITE_FAULT);return {};}
    return path;
}
fs::path saveBoxAs(HWND owner,Surface surface){
    IFileSaveDialog* dlg=nullptr;
    HRESULT hr=CoCreateInstance(CLSID_FileSaveDialog,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&dlg));
    if(FAILED(hr)){systemError(L"Не удалось открыть диалог сохранения",hr);return {};}
    const COMDLG_FILTERSPEC specs[]={{L"PNG (*.png)",L"*.png"},{L"JPEG (*.jpg;*.jpeg)",L"*.jpg;*.jpeg"},{L"PDF (*.pdf)",L"*.pdf"}};
    const wchar_t* ext[]={L"png",L"jpg",L"pdf"};
    dlg->SetFileTypes(3,specs);
    DWORD fmt=prefs.format<3?prefs.format:0;
    dlg->SetFileTypeIndex(fmt+1);
    dlg->SetDefaultExtension(ext[fmt]);
    DWORD flags=0;if(SUCCEEDED(dlg->GetOptions(&flags)))dlg->SetOptions(flags|FOS_OVERWRITEPROMPT|FOS_FORCEFILESYSTEM|FOS_PATHMUSTEXIST);
    if(prefs.folder[0]){
        std::error_code ec;fs::create_directories(prefs.folder,ec);
        IShellItem* folderItem=nullptr;
        if(SUCCEEDED(SHCreateItemFromParsingName(prefs.folder,nullptr,IID_PPV_ARGS(&folderItem)))){dlg->SetFolder(folderItem);folderItem->Release();}
    }
    SYSTEMTIME t;GetLocalTime(&t);wchar_t stamp[80];
    swprintf_s(stamp,L"Кадр_%04u-%02u-%02u_%02u-%02u-%02u",t.wYear,t.wMonth,t.wDay,t.wHour,t.wMinute,t.wSecond);
    dlg->SetFileName(prefs.baseName[0]?prefs.baseName:stamp);
    activePopup=owner;hr=dlg->Show(owner);activePopup=nullptr;
    if(hr==HRESULT_FROM_WIN32(ERROR_CANCELLED)){dlg->Release();return {};}
    if(FAILED(hr)){dlg->Release();systemError(L"Ошибка выбора файла",hr);return {};}
    UINT typeIdx=1;dlg->GetFileTypeIndex(&typeIdx);
    IShellItem* item=nullptr;hr=dlg->GetResult(&item);dlg->Release();
    if(FAILED(hr)||!item){systemError(L"Не удалось получить путь сохранения",hr);return {};}
    PWSTR rawPath=nullptr;hr=item->GetDisplayName(SIGDN_FILESYSPATH,&rawPath);item->Release();
    if(FAILED(hr)||!rawPath){systemError(L"Не удалось определить имя файла",hr);return {};}
    fs::path path=rawPath;CoTaskMemFree(rawPath);
    std::wstring e=path.extension().wstring();
    for(auto& ch:e)ch=(wchar_t) towlower(ch);
    DWORD outFmt=(e==L".jpg"||e==L".jpeg")?1:(e==L".pdf")?2:(e==L".png")?0:(typeIdx>=1&&typeIdx<=3?typeIdx-1:fmt);
    if(e.empty())path+=std::wstring(L".")+ext[outFmt];
    std::string bytes;
    if(!encode(bytes,outFmt,surface)){alert(L"Не удалось закодировать изображение.");return {};}
    bool existed=fs::exists(path);
    HANDLE f=CreateFileW(path.c_str(),GENERIC_WRITE,0,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(f==INVALID_HANDLE_VALUE){systemError(L"Не удалось открыть файл для записи",GetLastError());return {};}
    DWORD n=0;bool ok=bytes.size()<=MAXDWORD&&WriteFile(f,bytes.data(),DWORD(bytes.size()),&n,nullptr)&&n==bytes.size();
    DWORD err=ok?0:GetLastError();if(!CloseHandle(f)&&ok){err=GetLastError();ok=false;}
    if(!ok){if(!existed)DeleteFileW(path.c_str());systemError(L"Ошибка записи снимка",err?err:ERROR_WRITE_FAULT);return {};}
    return path;
}
#include "editor.inl"
void startCapture(bool repeat=false){
    if(overlay||dialog)return;
    dismissNotice();
    originX=GetSystemMetrics(SM_XVIRTUALSCREEN);originY=GetSystemMetrics(SM_YVIRTUALSCREEN);
    screenW=GetSystemMetrics(SM_CXVIRTUALSCREEN);screenH=GetSystemMetrics(SM_CYVIRTUALSCREEN);
    if(screenW<=0||screenH<=0)return;
    HDC desktop=GetDC(nullptr);auto info=bitmapInfo(screenW,screenH);
    frozenDC=CreateCompatibleDC(desktop);
    frozen=CreateDIBSection(desktop,&info,DIB_RGB_COLORS,(void**)&pixels,nullptr,0);
    if(frozen&&frozenDC)previousBitmap=SelectObject(frozenDC,frozen);
    bool ok=desktop&&previousBitmap&&BitBlt(frozenDC,0,0,screenW,screenH,desktop,originX,originY,SRCCOPY|CAPTUREBLT);
    GdiFlush();if(desktop)ReleaseDC(nullptr,desktop);
    if(!ok){releaseFrame();alert(L"Не удалось получить изображение рабочего стола.");return;}
    auto* rawPx=reinterpret_cast<DWORD*>(pixels);
    for(size_t i=0,total=size_t(screenW)*screenH;i<total;++i)rawPx[i]|=0xFF000000u;
    if(!prepareEditor()){releaseFrame();alert(L"Недостаточно памяти для редактора.");return;}
    box={};dragging=false;loadDefault();
    {Box last{};lastAreaKnown=lastArea(last);}
    if(repeat)restoreArea();
    overlay=CreateWindowExW(WS_EX_TOPMOST|WS_EX_TOOLWINDOW,L"Kadr.Selection",title,WS_POPUP|WS_CLIPCHILDREN,
        originX,originY,screenW,screenH,nullptr,nullptr,instance,nullptr);
    if(!overlay){clearEditor();releaseFrame();alert(L"Не удалось открыть выделение.");return;}
    ShowWindow(overlay,SW_SHOW);SetForegroundWindow(overlay);SetFocus(overlay);UpdateWindow(overlay);
}
void addTray(){
    tray.cbSize=sizeof(tray);tray.hWnd=host;tray.uID=1;tray.uFlags=NIF_ICON|NIF_TIP|NIF_MESSAGE;
    tray.uCallbackMessage=trayEvent;tray.hIcon=LoadIconW(instance,MAKEINTRESOURCEW(1));
    wcscpy_s(tray.szTip,L"Кадр by Nik — щёлкните для настроек");
    if(!Shell_NotifyIconW(NIM_ADD,&tray))SetTimer(host,1,2000,nullptr);
    else KillTimer(host,1);
}
LRESULT CALLBACK hostProc(HWND w,UINT msg,WPARAM wp,LPARAM lp){
    if(explorerRestart&&msg==explorerRestart){addTray();return 0;}
    switch(msg){
    case WM_TIMER:if(wp==1)addTray();else if(wp==2)dismissNotice();return 0;
    case WM_HOTKEY:startCapture(hotkeyLastArea);return 0;
    case captureMsg:startCapture();return 0;
    case WM_APP+4:startCapture(true);return 0;
    case settingsMsg:
        if(dialog){SetForegroundWindow(dialog);return 0;}
        if(!overlay){
            if(DialogBoxParamW(instance,MAKEINTRESOURCEW(2),w,settingsProc,0)==-1)systemError(L"Не удалось открыть настройки",GetLastError());
            dialog=nullptr;
        }
        return 0;
    case trayEvent:
        if(lp==WM_LBUTTONUP)PostMessageW(w,settingsMsg,0,0);
        else if(lp==WM_MBUTTONUP)PostMessageW(w,captureMsg,0,0);
        if(lp==WM_RBUTTONUP&&!dialog&&!overlay){
            HMENU menu=CreatePopupMenu();AppendMenuW(menu,MF_STRING,1,L"Сделать снимок");
            AppendMenuW(menu,MF_STRING,4,L"Повторить последнюю область");AppendMenuW(menu,MF_STRING,2,L"Настройки…");AppendMenuW(menu,MF_SEPARATOR,0,nullptr);
            AppendMenuW(menu,MF_STRING,3,L"Выход");POINT pt;GetCursorPos(&pt);SetForegroundWindow(w);
            int action=TrackPopupMenu(menu,TPM_RETURNCMD|TPM_RIGHTBUTTON,pt.x,pt.y,0,w,nullptr);
            DestroyMenu(menu);if(action)PostMessageW(w,action==1?captureMsg:action==2?settingsMsg:action==4?WM_APP+4:WM_CLOSE,0,0);
        }
        return 0;
    case WM_DISPLAYCHANGE:if(overlay)endCapture();return 0;
    case WM_DESTROY:dismissNotice();if(overlay)endCapture();Shell_NotifyIconW(NIM_DELETE,&tray);if(registered)UnregisterHotKey(w,hotId);PostQuitMessage(0);return 0;
    }
    return DefWindowProcW(w,msg,wp,lp);
}
int WINAPI wWinMain(HINSTANCE h,HINSTANCE,PWSTR,int){
    auto mutex=CreateMutexW(nullptr,FALSE,L"Local\\Kadr.ScreenCapture.SingleInstance.1");
    if(!mutex)return 1;
    if(GetLastError()==ERROR_ALREADY_EXISTS){
        HWND existing=FindWindowW(L"Kadr.Tray",nullptr);if(existing)PostMessageW(existing,settingsMsg,0,0);
        CloseHandle(mutex);return 0;
    }
    using DpiFn=BOOL(WINAPI*)(DPI_AWARENESS_CONTEXT);
    auto dpi=reinterpret_cast<DpiFn>(GetProcAddress(GetModuleHandleW(L"user32.dll"),"SetProcessDpiAwarenessContext"));
    if(!dpi||!dpi(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2))SetProcessDPIAware();
    instance=h;INITCOMMONCONTROLSEX cc{sizeof(cc),ICC_HOTKEY_CLASS|ICC_STANDARD_CLASSES|ICC_BAR_CLASSES};InitCommonControlsEx(&cc);
    HRESULT com=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    Gdiplus::GdiplusStartupInput input;ULONG_PTR gdip=0;
    if(FAILED(com)||Gdiplus::GdiplusStartup(&gdip,&input,nullptr)!=Gdiplus::Ok){alert(L"Не удалось запустить компоненты Windows.");return 1;}
    WNDCLASSW cls{};cls.hInstance=h;cls.lpfnWndProc=hostProc;cls.lpszClassName=L"Kadr.Tray";RegisterClassW(&cls);
    cls.style=CS_DBLCLKS;cls.lpfnWndProc=overlayProc;cls.lpszClassName=L"Kadr.Selection";cls.hCursor=LoadCursorW(nullptr,IDC_CROSS);RegisterClassW(&cls);
    host=CreateWindowW(L"Kadr.Tray",title,WS_POPUP,0,0,0,0,nullptr,nullptr,h,nullptr);
    if(!host){systemError(L"Не удалось запустить приложение",GetLastError());return 1;}
    explorerRestart=RegisterWindowMessageW(L"TaskbarCreated");addTray();
    bool first=!loadPrefs();loadStyles();hotkeyLastArea=loadHotkeyLastArea();
    // One-time step for settings saved by earlier builds: the default format becomes lossless PNG.
    // JPG stays available; choosing it in the settings afterwards is kept.
    DWORD lossless=0,flagSize=sizeof(lossless);
    if(RegGetValueW(HKEY_CURRENT_USER,settingsKey,L"LosslessDefault",RRF_RT_REG_DWORD,nullptr,&lossless,&flagSize)!=ERROR_SUCCESS||!lossless){
        lossless=1;
        if(prefs.format==1){prefs.format=0;if(!first&&savePrefs(prefs)!=ERROR_SUCCESS)lossless=0;}
        if(lossless)RegSetKeyValueW(HKEY_CURRENT_USER,settingsKey,L"LosslessDefault",REG_DWORD,&lossless,sizeof(lossless));
    }
    if(first){
        LONG e=setAuto(true);if(e!=ERROR_SUCCESS)systemError(L"Не удалось включить автозапуск",e);
        e=savePrefs(prefs);if(e!=ERROR_SUCCESS)systemError(L"Не удалось записать настройки",e);
    }
    registered=bindKey(prefs.hotkey,hotId);
    if(!registered)systemError(L"Горячая клавиша недоступна. Назначьте другую в настройках",GetLastError());
    if(first||!registered)PostMessageW(host,settingsMsg,0,0);
    MSG message{};while(GetMessageW(&message,nullptr,0,0)>0){TranslateMessage(&message);DispatchMessageW(&message);}
    Gdiplus::GdiplusShutdown(gdip);CoUninitialize();CloseHandle(mutex);return 0;
}
