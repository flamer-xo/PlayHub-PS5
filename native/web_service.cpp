// GPL-3.0-or-later. HTTP listener confined to read-only, profile-scoped Trofy data.
#include "web_service.hpp"
#include "reader_protocol.hpp"
#include "persistent_store.hpp"
#include "jxr_image.hpp"
#include "web_png.hpp"
#include "json.hpp"
#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cctype>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <cstring>
#include <deque>
#include <map>
#include <mutex>
#include <set>
#include <string_view>
#include <utility>
#include <arpa/inet.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>
extern "C" {
int sceUserServiceGetForegroundUser(int*);
#include "sha256.h"
}

namespace trofy {
namespace {
using Json=nlohmann::json;
using Clock=std::chrono::steady_clock;
using namespace std::chrono_literals;
constexpr auto session_age=2h;
constexpr std::size_t transfer_chunk=32768;
constexpr char internal_status[]="TROFY-WEB-BETA/19";
std::mutex web_jxr;
char avatar_event=0; // Written and consumed on the HTTP dispatcher thread.
struct FD {
    int n=-1;
    ~FD(){if(n>=0)close(n);}
    FD(int value):n(value){}
    FD(const FD&)=delete;
    FD& operator=(const FD&)=delete;
};
std::string field(const Json& j,const char* key,std::size_t max=250) {
    if(!j.is_object())return {};
    auto i=j.find(key);if(i==j.end()||!i->is_string())return {};
    const auto& s=i->get_ref<const std::string&>();
    return s.size()<=max?s:std::string{};
}
bool flag(const Json& j,const char* key,bool fallback=false) {
    if(!j.is_object())return fallback;
    auto i=j.find(key);return i!=j.end()&&i->is_boolean()?i->get<bool>():fallback;
}
double number(const Json& j,const char* key,double max,double fallback=0) {
    if(!j.is_object())return fallback;
    auto i=j.find(key);if(i==j.end()||!i->is_number())return fallback;
    double value=i->get<double>();return value>=0&&value<=max?value:fallback;
}
bool numeric(std::string_view s,std::uint64_t& out) {
    if(s.empty()||s.size()>16)return false;
    auto result=std::from_chars(s.data(),s.data()+s.size(),out);
    return result.ec==std::errc{}&&result.ptr==s.data()+s.size();
}
bool hex(std::string_view s,std::size_t length) {
    return s.size()==length&&s.find_first_not_of("0123456789abcdef")==s.npos;
}
std::string hex_bytes(const unsigned char* bytes,std::size_t size) {
    constexpr char alphabet[]="0123456789abcdef";
    std::string out(size*2,'0');
    for(std::size_t i=0;i<size;i++){out[2*i]=alphabet[bytes[i]>>4];out[2*i+1]=alphabet[bytes[i]&15];}
    return out;
}
std::string media_id(const std::string& key) {
    SHA256_CTX hash;unsigned char result[32];sha256_init(&hash);
    sha256_update(&hash,reinterpret_cast<const BYTE*>(key.data()),key.size());
    sha256_final(&hash,result);return hex_bytes(result,16);
}
bool equal_secret(std::string_view a,std::string_view b) {
    if(a.empty()||a.size()!=b.size())return false;
    unsigned diff=0;for(std::size_t i=0;i<a.size();i++)diff|=a[i]^b[i];
    return diff==0;
}
bool active_profile(unsigned profile) {
    int current=-1;return !sceUserServiceGetForegroundUser(&current)&&current!=-1&&static_cast<unsigned>(current)==profile;
}
enum class Availability {ready,unavailable,disabled,other_profile};
Availability profile_availability(unsigned profile){int current=-1;if(sceUserServiceGetForegroundUser(&current)||current<0)return Availability::unavailable;return static_cast<unsigned>(current)==profile?Availability::ready:Availability::other_profile;}
struct Config {
    Availability availability=Availability::unavailable;
    std::string pin,ticket;
    std::uint64_t expires=0;
    std::set<std::string> hidden;
};
Config config(unsigned profile) {
    Config result;
    result.availability=profile_availability(profile);
    if(result.availability!=Availability::ready)return result;
    result.availability=Availability::unavailable;
    auto prefs=Json::parse(cached_preferences(profile),nullptr,false);
    if(!prefs.is_object())return result;
    const auto web_settings=prefs.find("web");
    if(web_settings==prefs.end()||!web_settings->is_object())return result;
    const auto& web=*web_settings;
    const auto enabled=web.find("enabled");
    if(enabled==web.end()||!enabled->is_boolean())return result;
    if(!enabled->get<bool>()){result.availability=Availability::disabled;return result;}
    result.pin=field(web,"pin",6);
    if(result.pin.size()!=6||result.pin.find_first_not_of("0123456789")!=std::string::npos)return {};
    result.ticket=field(web,"ticket",32);
    if(!hex(result.ticket,32))result.ticket.clear();
    result.expires=static_cast<std::uint64_t>(number(web,"expires",32503680000000.0));
    if(prefs.contains("hiddenGames")&&prefs["hiddenGames"].is_array()){
        for(const auto& game:prefs["hiddenGames"])if(game.is_string()&&game.get_ref<const std::string&>().size()==9)result.hidden.insert(game.get<std::string>());
    }
    result.availability=Availability::ready;
    return result;
}
struct SessionState {
    Config current;
    bool available=false;
    std::string consumed_ticket;
    std::map<std::string,Clock::time_point> sessions;
    struct Download {std::string media;Clock::time_point expires;};
    std::map<std::string,Download> downloads;
    Clock::time_point limit_until{};
    unsigned failures=0;
    bool refresh(unsigned profile) {
        auto next=config(profile);
        available=next.availability==Availability::ready;
        if(next.availability==Availability::unavailable)return !current.pin.empty();
        if(next.pin!=current.pin){sessions.clear();downloads.clear();consumed_ticket=next.ticket;failures=0;}
        current=std::move(next);return !current.pin.empty();
    }
    std::string cookie_token(const std::string& header) const {
        std::string_view cookies=header;
        while(!cookies.empty()){
            auto semicolon=cookies.find(';');auto item=cookies.substr(0,semicolon);
            while(item.starts_with(' '))item.remove_prefix(1);
            if(item.starts_with("trofy_web=")){
                item.remove_prefix(10);return hex(item,64)?std::string(item):std::string{};
            }
            if(semicolon==cookies.npos)break;
            cookies.remove_prefix(semicolon+1);
        }
        return {};
    }
    bool valid_cookie(const std::string& header) const {
        auto found=sessions.find(cookie_token(header));
        return found!=sessions.end()&&Clock::now()<found->second;
    }
    std::string renew_cookie(const std::string& header){
        if(!valid_cookie(header))return {};
        const auto cookie=cookie_token(header);sessions[cookie]=Clock::now()+session_age;
        return "Set-Cookie: trofy_web="+cookie+"; HttpOnly; SameSite=Lax; Path=/api; Max-Age=7200\r\n";
    }
    std::string authorize_download(const std::string& media){
        const auto now=Clock::now();
        for(auto i=downloads.begin();i!=downloads.end();)
            if(i->second.expires<=now)i=downloads.erase(i);else ++i;
        if(downloads.size()>=16)return {};
        unsigned char random[16];arc4random_buf(random,sizeof random);
        auto token=hex_bytes(random,sizeof random);
        if(!downloads.emplace(token,Download{media,now+2min}).second)return {};
        return token;
    }
    bool valid_download(const std::string& token,const std::string& media)const {
        if(!hex(token,32))return false;
        auto i=downloads.find(token);
        return i!=downloads.end()&&i->second.media==media&&Clock::now()<i->second.expires;
    }
};
bool private_ipv4(std::uint32_t address){
    auto ip=ntohl(address);
    return (ip>>24)==10||(ip>>20)==0xac1||(ip>>16)==0xc0a8||(ip>>16)==0xa9fe;
}
struct LanAddress {
    std::string ip;
    std::uint32_t address=0,mask=0;
};
LanAddress local_address() {
    ifaddrs* list=nullptr;if(getifaddrs(&list)!=0)return {};
    LanAddress result;
    for(auto* item=list;item;item=item->ifa_next){
        if(!item->ifa_addr||item->ifa_addr->sa_family!=AF_INET||!(item->ifa_flags&IFF_UP)||(item->ifa_flags&IFF_LOOPBACK))continue;
        auto addr=reinterpret_cast<const sockaddr_in*>(item->ifa_addr)->sin_addr;
        if(!private_ipv4(addr.s_addr))continue;
        char ip[INET_ADDRSTRLEN]{};
        if(inet_ntop(AF_INET,&addr,ip,sizeof ip)){
            const auto mask=item->ifa_netmask&&item->ifa_netmask->sa_family==AF_INET
                ?reinterpret_cast<const sockaddr_in*>(item->ifa_netmask)->sin_addr.s_addr:htonl(0xffffff00);
            if(!mask)continue;
            result={ip,addr.s_addr,mask};
            if(!result.ip.starts_with("169.254."))break;
        }
    }
    freeifaddrs(list);return result;
}
bool transmit(int socket,const void* source,std::size_t size,Clock::time_point until) {
    auto bytes=static_cast<const unsigned char*>(source);
    while(size&&Clock::now()<until){
        pollfd wait{socket,POLLOUT,0};
        if(poll(&wait,1,200)<=0)continue;
        auto count=send(socket,bytes,std::min(size,transfer_chunk),MSG_DONTWAIT);
        if(count<0&&(errno==EINTR||errno==EAGAIN||errno==EWOULDBLOCK))continue;
        if(count<=0)return false;
        bytes+=count;size-=static_cast<std::size_t>(count);
    }
    return size==0;
}
bool is_custom_id_sv(std::string_view id){
    return id.size()==9&&id.starts_with("CUST")&&id.find_first_not_of("0123456789",4)==id.npos;
}
bool is_custom_upload_path(std::string_view path){
    constexpr std::string_view prefix="/api/custom-games/";
    if(!path.starts_with(prefix)||path.size()<prefix.size()+10)return false;
    auto rest=path.substr(prefix.size());
    if(rest.size()<10||!is_custom_id_sv(rest.substr(0,9)))return false;
    auto tail=rest.substr(9);
    return tail=="/upload-cover"||tail=="/upload-background"||tail=="/upload-gallery";
}
bool is_backup_import_path(std::string_view method,std::string_view path){
    return method=="POST"&&(path=="/api/backup/import"||path=="/api/backup/import?mode=merge"||path=="/api/backup/import?mode=replace");
}
bool is_simple_json_post(std::string_view method,std::string_view path){
    return method=="POST"&&(path=="/api/preferences"||path=="/api/wrapped-profile");
}
bool is_avatar_upload_post(std::string_view method,std::string_view path){
    return method=="POST"&&path=="/api/wrapped-avatar";
}
bool parse_profile_avatar_route(std::string_view path,std::string& out_key,bool& out_meta){
    out_key.clear();out_meta=false;
    const auto q=path.find('?');
    if(q!=path.npos)path=path.substr(0,q);
    if(path=="/api/profile-avatar")return true;
    if(path=="/api/profile-avatar/meta"){out_meta=true;return true;}
    constexpr std::string_view prefix="/api/profile-avatar/";
    if(!path.starts_with(prefix))return false;
    auto rest=path.substr(prefix.size());
    if(rest.ends_with("/meta")){out_meta=true;rest=rest.substr(0,rest.size()-5);}
    if(rest.empty()||rest.size()>32||rest[0]=='.'||rest=="."||rest=="..")return false;
    for(unsigned char c:rest){
        const bool ok=(c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='_'||c=='-';
        if(!ok)return false;
    }
    out_key.assign(rest);
    return true;
}
bool is_profile_avatar_mutation(std::string_view method,std::string_view path){
    if(method!="POST"&&method!="PUT"&&method!="DELETE")return false;
    std::string key;bool meta=false;
    return parse_profile_avatar_route(path,key,meta)&&!meta;
}
bool is_npwr_sv(std::string_view id){
    return id.size()==12&&id.starts_with("NPWR")&&id[9]=='_'&&id.find_first_not_of("0123456789",4)==9&&id.find_first_not_of("0123456789",10)==id.npos;
}
bool is_playtime_post(std::string_view method,std::string_view path){
    if(method!="POST")return false;
    constexpr std::string_view prefix="/api/playtime/";
    if(!path.starts_with(prefix))return false;
    auto rest=path.substr(prefix.size());
    return rest.size()==9&&(rest.starts_with("PPSA")||rest.starts_with("CUSA")||rest.starts_with("CUST"))&&rest.find_first_not_of("0123456789",4)==rest.npos;
}
bool is_custom_json_post(std::string_view method,std::string_view path){
    if(method!="POST")return false;
    if(path=="/api/custom-games"||path=="/api/custom-games/reorder")return true;
    constexpr std::string_view prefix="/api/custom-games/";
    if(!path.starts_with(prefix))return false;
    auto rest=path.substr(prefix.size());
    if(rest.size()==9&&is_custom_id_sv(rest))return true;
    if(rest.size()==16&&is_custom_id_sv(rest.substr(0,9))&&rest.substr(9)=="/delete")return true;
    return false;
}
bool is_ps4_progress_json_post(std::string_view method,std::string_view path){
    if(method!="POST")return false;
    constexpr std::string_view prefix="/api/ps4-progress/";
    if(!path.starts_with(prefix))return false;
    return is_npwr_sv(path.substr(prefix.size()));
}
bool is_ps4_progress_import_post(std::string_view method,std::string_view path){
    if(method!="POST")return false;
    constexpr std::string_view prefix="/api/ps4-progress/";
    constexpr std::string_view suffix="/import-db";
    if(!path.starts_with(prefix)||!path.ends_with(suffix))return false;
    auto mid=path.substr(prefix.size(),path.size()-prefix.size()-suffix.size());
    return is_npwr_sv(mid);
}
std::uint64_t request_body_limit(std::string_view method,std::string_view path){
    if(is_backup_import_path(method,path))return 64ULL*1024*1024;
    if(is_ps4_progress_import_post(method,path))return 32ULL*1024*1024;
    if(method=="POST"&&is_custom_upload_path(path))return path.ends_with("/upload-gallery")?4*1024*1024:2*1024*1024;
    if(is_avatar_upload_post(method,path))return 2*1024*1024;
    if((method=="POST"||method=="PUT")&&is_profile_avatar_mutation(method,path))return 2*1024*1024;
    if(is_custom_json_post(method,path)||is_playtime_post(method,path)||is_simple_json_post(method,path)||is_ps4_progress_json_post(method,path))return 65536;
    return 128;
}
struct Request {
    std::string method,path,body;
    std::map<std::string,std::string> headers;
    bool too_large=false;
    std::string header(const char* key)const {auto i=headers.find(key);return i==headers.end()?std::string{}:i->second;}
};
bool read_request(int socket,Request& out) {
    const auto start=Clock::now();
    auto until=start+2s;
    std::string text;std::size_t body_start=0;std::uint64_t length=0;std::uint64_t max_body=128;
    while(Clock::now()<until&&( !text.empty() || Clock::now()<start+500ms )){
        char buffer[16384];pollfd wait{socket,POLLIN,0};
        if(poll(&wait,1,100)<=0)continue;
        auto count=recv(socket,buffer,sizeof buffer,MSG_DONTWAIT);
        if(count<0&&(errno==EINTR||errno==EAGAIN||errno==EWOULDBLOCK))continue;
        if(count<=0)return false;
        if(text.size()+static_cast<std::size_t>(count)>8320+max_body){out.too_large=true;return false;}
        text.append(buffer,static_cast<std::size_t>(count));
        if(!body_start){
            auto end=text.find("\r\n\r\n");
            if(end==text.npos){if(text.size()>8192)return false;continue;}
            body_start=end+4;
            auto line=text.find("\r\n"),first=text.find(' '),second=text.find(' ',first+1);
            if(first>=line||second>=line||text.substr(second+1,line-second-1)!="HTTP/1.1")return false;
            out.method=text.substr(0,first);out.path=text.substr(first+1,second-first-1);
            if(out.path.empty()||out.path[0]!='/'||out.path.size()>240)return false;
            for(auto pos=line+2;pos<end;){
                auto next=text.find("\r\n",pos),colon=text.find(':',pos);
                if(colon>=next||next>end||colon==pos||out.headers.size()>=40)return false;
                auto name=text.substr(pos,colon-pos);
                for(char& c:name)c=static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                auto value=text.substr(colon+1,next-colon-1);
                auto first_value=value.find_first_not_of(" \t");
                if(first_value!=value.npos)value.erase(0,first_value);else value.clear();
                out.headers.try_emplace(std::move(name),std::move(value));
                pos=next+2;
            }
            if(out.headers.contains("transfer-encoding"))return false;
            max_body=request_body_limit(out.method,out.path);
            if(out.headers.contains("content-length")){
                if(!numeric(out.header("content-length"),length))return false;
                if(length>max_body){out.too_large=true;return false;}
            }
            if(max_body>65536){
                until=max_body>4*1024*1024?start+90s:start+15s;
                if(length<=max_body)text.reserve(std::min<std::size_t>(body_start+static_cast<std::size_t>(length),body_start+64*1024*1024));
            }
        }
        if(text.size()>=body_start+length){out.body=text.substr(body_start,static_cast<std::size_t>(length));return true;}
    }
    return false;
}
bool response_head(int fd,const char* status,const char* type,std::uint64_t length,const std::string& extra={},const char* caching="no-store") {
    const std::string header=std::string("HTTP/1.1 ")+status+"\r\nContent-Type: "+type+"\r\nContent-Length: "+std::to_string(length)+
        "\r\nConnection: close\r\nCache-Control: "+caching+"\r\nX-Content-Type-Options: nosniff\r\nReferrer-Policy: no-referrer\r\n"
        "Content-Security-Policy: default-src 'self'; img-src 'self' data:; frame-ancestors 'none'; base-uri 'none'; form-action 'self'\r\n"+extra+"\r\n";
    return transmit(fd,header.data(),header.size(),Clock::now()+2s);
}
void reply(int fd,const char* status,const std::string& body={},const char* type="text/plain",const std::string& extra={}) {
    if(response_head(fd,status,type,body.size(),extra)&&!body.empty())transmit(fd,body.data(),body.size(),Clock::now()+3s);
}
void pair(int fd,const Request& req,SessionState& state,const std::string& origin) {
    if(req.header("origin")!=origin||req.header("content-type")!="application/json"){reply(fd,"403 Forbidden");return;}
    const auto now=Clock::now();
    if(now>=state.limit_until){state.limit_until=now+60s;state.failures=0;}
    if(state.failures>=5){reply(fd,"429 Too Many Requests",{},"text/plain","Retry-After: 60\r\n");return;}
    auto input=Json::parse(req.body,nullptr,false);
    auto pin=field(input,"pin",6),ticket=field(input,"ticket",32);
    bool valid=equal_secret(pin,state.current.pin);
    const auto wall=static_cast<std::uint64_t>(std::time(nullptr))*1000;
    if(!valid&&hex(ticket,32)&&equal_secret(ticket,state.current.ticket)&&ticket!=state.consumed_ticket
       &&state.current.expires>wall&&state.current.expires-wall<=95000){
        state.consumed_ticket=ticket;valid=true;
    }
    if(!valid){++state.failures;reply(fd,"401 Unauthorized");return;}
    for(auto i=state.sessions.begin();i!=state.sessions.end();){
        if(i->second<=now)i=state.sessions.erase(i);else ++i;
    }
    if(state.sessions.size()>=16)state.sessions.erase(state.sessions.begin());
    unsigned char random[32];arc4random_buf(random,sizeof random);
    auto cookie=hex_bytes(random,sizeof random);
    state.sessions.emplace(cookie,now+session_age);
    reply(fd,"204 No Content",{},"text/plain","Set-Cookie: trofy_web="+cookie+"; HttpOnly; SameSite=Lax; Path=/api; Max-Age=7200\r\n");
}
bool game_id(const std::string& id){
    return id.size()==9&&(id.starts_with("PPSA")||id.starts_with("CUSA")||id.starts_with("CUST"))&&id.find_first_not_of("0123456789",4)==id.npos;
}
bool real_game_id(const std::string& id){
    return id.size()==9&&(id.starts_with("PPSA")||id.starts_with("CUSA"))&&id.find_first_not_of("0123456789",4)==id.npos;
}
const char* mime(const std::string& extension) {
    if(extension=="png"||extension=="custom-png")return "image/png";
    if(extension=="jpg"||extension=="jpeg"||extension=="custom-jpg")return "image/jpeg";
    if(extension=="jxr")return "image/vnd.ms-photo";
    if(extension=="mp4")return "video/mp4";
    if(extension=="webm")return "video/webm";
    return "application/octet-stream";
}
std::string extension(const std::string& name){auto dot=name.rfind('.');return dot==name.npos?std::string{}:name.substr(dot+1);}
bool valid_capture_link_sv(std::string_view link){
    if(link.empty())return false;
    if(link.size()==9&&(link.starts_with("PPSA")||link.starts_with("CUSA"))&&link.find_first_not_of("0123456789",4)==link.npos)return true;
    constexpr std::string_view prefix="_QkVidEdt/";
    if(!link.starts_with(prefix))return false;
    auto seg=link.substr(prefix.size());
    if(seg.empty()||seg.size()>120||seg[0]=='.'||seg=="."||seg=="..")return false;
    if(seg.find('/')!=seg.npos||seg.find('\\')!=seg.npos||seg.find("..")!=seg.npos)return false;
    for(unsigned char c:seg)if(c<0x20||c==0x7f)return false;
    return true;
}
std::string capture_owner_id(std::string_view key){
    if(key.starts_with("custom_gallery/")){
        auto rest=key.substr(15);
        return rest.size()>=9?std::string(rest.substr(0,9)):std::string{};
    }
    auto first=key.find('/');
    if(first==key.npos)return {};
    auto second=key.find('/',first+1);
    if(second==key.npos)return {};
    auto ns=key.substr(first+1,second-first-1);
    if(ns!="NPXS40087"&&ns!="NPXS20001")return {};
    if(second+1+9>key.size())return {};
    return std::string(key.substr(second+1,9));
}
struct Catalog {
    Json view={{"games",Json::array()},{"trophies",Json::array()},{"captures",Json::array()}};
    std::set<std::string> games;
    std::map<std::string,std::string> media;
    std::map<std::string,std::string> bindings;
    std::map<std::string,std::string> capture_links;
    std::map<std::string,std::string> game_titles;
    std::set<std::string> trophy_ids;
    bool ready=false;
};
Json browser_capture(Catalog& catalog,const Json& capture,std::map<std::string,std::string>& media,bool allow_unlinked=false) {
    auto game=field(capture,"gameId",16),key=field(capture,"id",240);
    const bool video=key.starts_with("video/");
    const bool custom_gal=key.starts_with("custom_gallery/");
    if((!catalog.games.contains(game)&&!(allow_unlinked&&game=="_unlinked"))||(!video&&!key.starts_with("photo/")&&!custom_gal))return nullptr;
    auto suffix=extension(key),id=media_id(key);
    for(auto& c:suffix)if(c>='A'&&c<='Z')c=static_cast<char>(c-'A'+'a');
    if(std::string_view(mime(suffix))=="application/octet-stream")return nullptr;
    const bool is_vid_file=(suffix=="mp4"||suffix=="webm");
    media.emplace(id,key);
    auto item=Json{{"id",id},{"gameId",game},{"kind",is_vid_file?"video":"photo"},{"title",field(capture,"title")},
        {"format",suffix},{"hdr",suffix=="jxr"},
        {"date",field(capture,"date",80)},{"preview","/api/preview/"+id},{"source","/api/media/"+id},
        {"downloadSource","/api/download/"+id},{"fileName","playhub-"+id+"."+suffix},
        {"trophyIds",Json::array()}};
    if(capture.contains("trophyIds")&&capture["trophyIds"].is_array()){
        for(const auto& link:capture["trophyIds"])if(link.is_string()&&catalog.trophy_ids.contains(link.get<std::string>()))item["trophyIds"].push_back(link);
    }
    auto ms=static_cast<unsigned>(number(capture,"durationMs",3600000));
    if(is_vid_file&&ms){char duration[14];std::snprintf(duration,sizeof duration,"%u:%02u",ms/60000,(ms/1000)%60);item["duration"]=duration;}
    return item;
}
Catalog make_catalog(const Roots& roots,unsigned profile,const Config& settings) {
    Catalog out;auto cached=Json::parse(cached_catalog(profile),nullptr,false);
    auto portable_store=Json::parse(load_portable_catalog_json(),nullptr,false);
    auto custom_store_pre=Json::parse(load_custom_games_json(),nullptr,false);
    const bool has_portable=portable_store.is_object()&&portable_store.contains("games")&&portable_store["games"].is_array()&&!portable_store["games"].empty();
    const bool has_custom=custom_store_pre.is_object()&&custom_store_pre.contains("games")&&custom_store_pre["games"].is_array()&&!custom_store_pre["games"].empty();
    if(!cached.is_object()||!cached.contains("games")||!cached["games"].is_array()){
        if(!has_portable&&!has_custom)return out;
        cached=Json{{"games",Json::array()},{"trophies",Json::array()},{"memories",Json::array()}};
    }
    out.ready=true;
    auto po_store=Json::parse(load_playtime_overrides_json(),nullptr,false);
    const Json overrides=(po_store.is_object()&&po_store.contains("overrides")&&po_store["overrides"].is_object())
        ?po_store["overrides"]:Json::object();
    std::set<std::string> real_npwrs;
    for(const auto& g:cached["games"]){
        auto id=field(g,"id",9);if(!real_game_id(id)||settings.hidden.contains(id))continue;
        out.games.insert(id);
        const auto bind=field(g,"trophyBinding",12);
        if(!bind.empty())real_npwrs.insert(bind);
        out.bindings.emplace(id,bind);
        const auto raw_title=field(g,"title");
        out.game_titles.emplace(id,raw_title.empty()?id:raw_title);
        const bool title_editable=raw_title.empty()||raw_title==id||flag(g,"customTitle");
        const double sys_min=g.contains("systemMinutes")&&g["systemMinutes"].is_number()
            ?number(g,"systemMinutes",1e8):number(g,"minutes",1e8);
        double mins=number(g,"minutes",1e8);
        bool time_known=flag(g,"timeKnown");
        bool overridden=flag(g,"playtimeOverridden");
        if(overrides.contains(id)&&overrides[id].is_object()&&overrides[id].contains("minutes")&&overrides[id]["minutes"].is_number_integer()){
            const auto ov=overrides[id]["minutes"].get<std::int64_t>();
            if(ov>=0&&ov<=6000000){mins=static_cast<double>(ov);time_known=true;overridden=true;}
        }
        Json item={{"id",id},{"title",raw_title.empty()?id:raw_title},
            {"titleEditable",title_editable},
            {"genre",field(g,"genre")},{"description",field(g,"description",1200)},
            {"art","/api/cover/"+id},{"hours",mins/60.0},{"systemMinutes",sys_min},
            {"playtimeOverridden",overridden},
            {"timeKnown",time_known},{"earned",number(g,"earned",100000)},
            {"total",number(g,"total",100000)},{"trophiesKnown",flag(g,"trophiesKnown")},
            {"unknownTrophies",number(g,"unknownTrophies",100000)},
            {"hiddenCount",number(g,"hiddenCount",100000)},
            {"platform",id.starts_with("PPSA")?"PS5":"PS4"},{"lastPlayed",field(g,"lastPlayed",40)}};
        if(flag(g,"platinum"))item["platinum"]=true;
        if(g.contains("trophyCounts")&&g["trophyCounts"].is_object())item["trophyCounts"]=g["trophyCounts"];
        out.view["games"].push_back(std::move(item));
    }
    std::map<std::string,Json> cached_custom;
    for(const auto& g:cached["games"]){
        auto id=field(g,"id",9);if(is_custom_id_sv(id))cached_custom.emplace(id,g);
    }
    Json live_custom_trophies=Json::array();
    std::set<std::string> live_custom_ids;
    std::map<std::string,std::string> cap_title_to_custom;
    std::vector<std::string> custom_ids_for_gallery;
    auto custom_store=Json::parse(load_custom_games_json(),nullptr,false);
    if(custom_store.is_object()&&custom_store.contains("games")&&custom_store["games"].is_array()){
        unsigned idx=0;
        for(const auto& g:custom_store["games"]){
            auto id=field(g,"id",9);if(!is_custom_id_sv(id)||settings.hidden.contains(id)||out.games.contains(id))continue;
            out.games.insert(id);
            custom_ids_for_gallery.push_back(id);
            const auto raw_title=field(g,"title",120);
            out.game_titles.emplace(id,raw_title.empty()?id:raw_title);
            const auto bg_file=field(g,"backgroundFile",80);
            const auto cover_file=field(g,"coverFile",80);
            const auto updated=field(g,"updatedAt",40);
            auto npwr=field(g,"linked_npwr",12);
            if(npwr.empty())npwr=field(g,"trophyNpwrId",12);
            if(!is_npwr_sv(npwr))npwr.clear();
            auto linked_cap=field(g,"linkedCaptureTitleId",140);
            if(linked_cap.empty())linked_cap=field(g,"linkedTitleId",140);
            if(!valid_capture_link_sv(linked_cap))linked_cap.clear();
            if(!linked_cap.empty()){
                out.capture_links.emplace(id,linked_cap);
                if(real_game_id(linked_cap))cap_title_to_custom.emplace(linked_cap,id);
            }
            const double mins=(g.contains("minutes")&&g["minutes"].is_number())?number(g,"minutes",6000000):0;
            unsigned earned=0,total=0,unknown=0,hidden_count=0;
            bool trophies_known=false,has_trophies=false,trophy_dup=false,platinum=false;
            Json trophy_counts=Json::object();
            if(!npwr.empty()){
                trophy_dup=real_npwrs.contains(npwr);
                bool loaded_live=false;
                if(!roots.states.empty()&&!roots.definitions.empty()){
                    auto live=Json::parse(web_linked_trophies(roots,profile,npwr,id),nullptr,false);
                    if(live.is_object()&&flag(live,"valid")){
                        earned=static_cast<unsigned>(number(live,"earned",100000));
                        total=static_cast<unsigned>(number(live,"total",100000));
                        unknown=static_cast<unsigned>(number(live,"unknown",100000));
                        hidden_count=static_cast<unsigned>(number(live,"hiddenCount",100000));
                        trophies_known=total>0&&unknown==0;
                        has_trophies=total>0;
                        platinum=flag(live,"platinum");
                        if(live.contains("tiers")&&live["tiers"].is_object())trophy_counts=live["tiers"];
                        if(live.contains("trophies")&&live["trophies"].is_array()){
                            live_custom_ids.insert(id);
                            for(auto& tr:live["trophies"])live_custom_trophies.push_back(std::move(tr));
                        }
                        loaded_live=true;
                    }
                }
                if(!loaded_live){
                    auto pt_raw=read_portable_trophies_json(npwr);
                    if(pt_raw.empty())pt_raw=read_portable_trophies_json(id);
                    if(!pt_raw.empty()){
                        auto pt=Json::parse(pt_raw,nullptr,false);
                        if(pt.is_object()&&pt.contains("trophies")&&pt["trophies"].is_array()){
                            unsigned pe=0,pg=0,ps=0,pb=0,pp=0,ph=0;
                            bool pplat=false;
                            unsigned tidx=0;
                            for(const auto& tr:pt["trophies"]){
                                if(!tr.is_object())continue;
                                auto grade=field(tr,"grade",16);if(grade.empty())grade=field(tr,"tier",16);
                                if(grade!="platinum"&&grade!="gold"&&grade!="silver"&&grade!="bronze")grade="bronze";
                                const bool unl=flag(tr,"unlocked",flag(tr,"earned"));
                                const bool hid=flag(tr,"hidden");
                                if(hid)++ph;
                                if(unl){++pe;if(grade=="platinum"){++pp;pplat=true;}else if(grade=="gold")++pg;else if(grade=="silver")++ps;else ++pb;}
                                char idbuf[32]{};std::snprintf(idbuf,sizeof idbuf,"%s-%04u",id.c_str(),tidx++);
                                auto tname=field(tr,"name",200);if(tname.empty())tname=field(tr,"title",200);
                                auto tdet=field(tr,"detail",1000);if(tdet.empty())tdet=field(tr,"description",1000);
                                auto twhen=field(tr,"unlockTimestamp",40);if(twhen.empty())twhen=field(tr,"earnedAt",40);
                                Json trow={{"id",std::string(idbuf)},{"gameId",id},{"tier",grade},{"title",tname},
                                    {"description",tdet},{"earned",unl},{"stateKnown",true},{"hidden",hid}};
                                if(unl&&!twhen.empty())trow["earnedAt"]=twhen;
                                live_custom_trophies.push_back(std::move(trow));
                            }
                            if(tidx>0){
                                earned=pe;total=tidx;unknown=0;hidden_count=ph;trophies_known=true;has_trophies=true;platinum=pplat;
                                trophy_counts={{"platinum",pp},{"gold",pg},{"silver",ps},{"bronze",pb}};
                                live_custom_ids.insert(id);
                                loaded_live=true;
                            }
                        }
                    }
                }
                if(!loaded_live){
                    if(auto it=cached_custom.find(id);it!=cached_custom.end()&&field(it->second,"trophyBinding",12)==npwr&&flag(it->second,"hasTrophies")){
                        earned=static_cast<unsigned>(number(it->second,"earned",100000));
                        total=static_cast<unsigned>(number(it->second,"total",100000));
                        unknown=static_cast<unsigned>(number(it->second,"unknownTrophies",100000));
                        hidden_count=static_cast<unsigned>(number(it->second,"hiddenCount",100000));
                        trophies_known=flag(it->second,"trophiesKnown");
                        platinum=flag(it->second,"platinum");
                        if(it->second.contains("trophyCounts")&&it->second["trophyCounts"].is_object())trophy_counts=it->second["trophyCounts"];
                        has_trophies=total>0;
                    }
                }
                out.bindings.emplace(id,has_trophies?npwr:std::string{});
            }else{
                out.bindings.emplace(id,"");
            }
            const std::string ver=(updated.empty()&&npwr.empty())?"":("?v="+media_id(id+":"+cover_file+":"+bg_file+":"+updated).substr(0,8));
            const auto plat=field(g,"platform",4);
            const auto order=static_cast<unsigned>(number(g,"order",100000,idx));
            Json item={{"id",id},{"title",raw_title.empty()?id:raw_title},
                {"titleEditable",false},{"custom",true},{"order",order},
                {"genre",field(g,"genre",60)},{"description",field(g,"description",400)},
                {"art","/api/cover/"+id+ver},{"hasBackground",!bg_file.empty()},
                {"hours",mins/60.0},{"timeKnown",mins>0},
                {"earned",earned},{"total",total},{"trophiesKnown",trophies_known},
                {"unknownTrophies",unknown},{"hiddenCount",hidden_count},
                {"hasTrophies",has_trophies},{"trophyDuplicate",trophy_dup},
                {"linked_npwr",npwr},{"linkedCaptureTitleId",linked_cap},{"platinum",platinum},
                {"platform",plat=="PS4"?"PS4":"PS5"},{"lastPlayed",field(g,"lastPlayed",40)}};
            if(!trophy_counts.empty())item["trophyCounts"]=std::move(trophy_counts);
            if(!bg_file.empty())item["background"]="/api/background/"+id+ver;
            out.view["games"].push_back(std::move(item));
            idx++;
        }
    }
    // Zero-duplicate native game recovery from portable_catalog_snapshot.json
    Json portable_trophies=Json::array();
    if(has_portable){
        for(const auto& pg:portable_store["games"]){
            if(!pg.is_object())continue;
            auto tid=field(pg,"originalTitleId",9);
            if(!real_game_id(tid)||settings.hidden.contains(tid)||out.games.contains(tid))continue;
            out.games.insert(tid);
            const auto ptitle=field(pg,"title",120);
            out.game_titles.emplace(tid,ptitle.empty()?tid:ptitle);
            auto pnpwr=field(pg,"npCommId",12);
            if(!is_npwr_sv(pnpwr))pnpwr.clear();
            if(!pnpwr.empty())real_npwrs.insert(pnpwr);
            out.bindings.emplace(tid,pnpwr);
            double mins=(pg.contains("minutes")&&pg["minutes"].is_number())?number(pg,"minutes",6000000):0;
            bool overridden=false;
            if(overrides.contains(tid)&&overrides[tid].is_object()&&overrides[tid].contains("minutes")&&overrides[tid]["minutes"].is_number_integer()){
                const auto ov=overrides[tid]["minutes"].get<std::int64_t>();
                if(ov>=0&&ov<=6000000){mins=static_cast<double>(ov);overridden=true;}
            }
            unsigned earned=0,total=0,unknown=0,hidden_count=0;
            bool trophies_known=false,platinum=false;
            Json trophy_counts=Json::object();
            if(pg.contains("trophySummary")&&pg["trophySummary"].is_object()){
                const auto& ts=pg["trophySummary"];
                earned=static_cast<unsigned>(number(ts,"earned",100000));
                total=static_cast<unsigned>(number(ts,"total",100000));
                unknown=static_cast<unsigned>(number(ts,"unknownTrophies",100000));
                hidden_count=static_cast<unsigned>(number(ts,"hiddenCount",100000));
                trophies_known=flag(ts,"trophiesKnown",total>0&&unknown==0);
                platinum=flag(ts,"platinumEarned",number(ts,"platinum",100000)>0);
                trophy_counts={{"platinum",number(ts,"platinum",100000)},{"gold",number(ts,"gold",100000)},
                    {"silver",number(ts,"silver",100000)},{"bronze",number(ts,"bronze",100000)}};
            }
            auto tkey=tid;
            auto tf=field(pg,"trophyFile",80);
            if(tf.starts_with("portable_trophies/")&&tf.ends_with(".json"))tkey=tf.substr(18,tf.size()-23);
            else if(!pnpwr.empty())tkey=pnpwr;
            auto pt_raw=read_portable_trophies_json(tkey);
            if(pt_raw.empty()&&tkey!=tid)pt_raw=read_portable_trophies_json(tid);
            if(!pt_raw.empty()){
                auto pt=Json::parse(pt_raw,nullptr,false);
                if(pt.is_object()&&pt.contains("trophies")&&pt["trophies"].is_array()){
                    unsigned tidx=0;
                    for(const auto& tr:pt["trophies"]){
                        if(!tr.is_object())continue;
                        auto grade=field(tr,"grade",16);if(grade.empty())grade=field(tr,"tier",16);
                        if(grade!="platinum"&&grade!="gold"&&grade!="silver"&&grade!="bronze")grade="bronze";
                        const bool unl=flag(tr,"unlocked",flag(tr,"earned"));
                        const bool hid=flag(tr,"hidden");
                        char idbuf[32]{};std::snprintf(idbuf,sizeof idbuf,"%s-%04u",tid.c_str(),tidx++);
                        auto tname=field(tr,"name",200);if(tname.empty())tname=field(tr,"title",200);
                        auto tdet=field(tr,"detail",1000);if(tdet.empty())tdet=field(tr,"description",1000);
                        auto twhen=field(tr,"unlockTimestamp",40);if(twhen.empty())twhen=field(tr,"earnedAt",40);
                        Json trow={{"id",std::string(idbuf)},{"gameId",tid},{"tier",grade},{"title",tname},
                            {"description",tdet},{"earned",unl},{"stateKnown",true},{"hidden",hid}};
                        if(unl&&!twhen.empty())trow["earnedAt"]=twhen;
                        portable_trophies.push_back(std::move(trow));
                    }
                }
            }
            const auto pplat=field(pg,"platform",4);
            Json item={{"id",tid},{"title",ptitle.empty()?tid:ptitle},
                {"titleEditable",false},{"portableSnapshot",true},
                {"genre",field(pg,"genre",60)},{"description",field(pg,"description",1200)},
                {"art","/api/cover/"+tid},{"hours",mins/60.0},{"systemMinutes",mins},
                {"playtimeOverridden",overridden},{"timeKnown",mins>0},
                {"earned",earned},{"total",total},{"trophiesKnown",trophies_known},
                {"unknownTrophies",unknown},{"hiddenCount",hidden_count},
                {"hasTrophies",total>0},{"platinum",platinum},
                {"platform",pplat=="PS4"?"PS4":(tid.starts_with("CUSA")?"PS4":"PS5")},
                {"lastPlayed",field(pg,"lastPlayed",40)}};
            if(!trophy_counts.empty())item["trophyCounts"]=std::move(trophy_counts);
            out.view["games"].push_back(std::move(item));
        }
    }
    auto push_trophy=[&](const Json& t){
        auto title=field(t,"gameId",9),id=field(t,"id",32),tier=field(t,"tier",10);
        if(!out.games.contains(title)||id.size()!=14||!id.starts_with(title+"-")
           ||id.find_first_not_of("0123456789",10)!=id.npos
           ||(tier!="bronze"&&tier!="silver"&&tier!="gold"&&tier!="platinum"))return;
        const bool known=flag(t,"stateKnown",true),earned=flag(t,"earned"),hidden=flag(t,"hidden",false);
        out.trophy_ids.insert(id);
        auto item=Json{{"id",id},{"gameId",title},{"tier",tier},{"title",field(t,"title")},
            {"description",field(t,"description",1000)},{"earned",earned},{"stateKnown",known},{"hidden",hidden}};
        if(known&&earned){
            item["icon"]="/api/trophy/"+id;
            const auto when=field(t,"earnedAt",40);
            if(!when.empty())item["earnedAt"]=when;
        }
        out.view["trophies"].push_back(std::move(item));
    };
    for(const auto& t:cached["trophies"]){
        if(live_custom_ids.contains(field(t,"gameId",9)))continue;
        push_trophy(t);
    }
    for(const auto& t:live_custom_trophies)push_trophy(t);
    for(const auto& t:portable_trophies)push_trophy(t);
    for(auto& game:out.view["games"]){
        auto id=field(game,"id",9);
        if(!flag(game,"platinum")){
            game["platinum"]=std::any_of(out.view["trophies"].begin(),out.view["trophies"].end(),[&](const Json& t){
                return field(t,"gameId",9)==id&&field(t,"tier",10)=="platinum"&&flag(t,"stateKnown")&&flag(t,"earned");});
        }
    }
    std::set<std::string> seen_captures;
    if(!roots.media.empty()){
        std::vector<std::string> game_ids;
        std::map<std::string,std::string> media_bindings=out.bindings;
        for(const auto& game:out.view["games"]){
            auto id=field(game,"id",9);
            if(real_game_id(id))game_ids.push_back(std::move(id));
        }
        for(const auto& [cust_id,cap_id]:out.capture_links){
            if(real_game_id(cap_id)){
                if(std::find(game_ids.begin(),game_ids.end(),cap_id)==game_ids.end())game_ids.push_back(cap_id);
                if(auto it=out.bindings.find(cust_id);it!=out.bindings.end()&&!it->second.empty())media_bindings.emplace(cap_id,it->second);
            }else if(std::find(game_ids.begin(),game_ids.end(),cust_id)==game_ids.end()){
                game_ids.push_back(cust_id);
            }
        }
        auto trophies=Json::array();
        for(const auto& trophy:out.view["trophies"])trophies.push_back(Json{{"id",field(trophy,"id",32)}});
        auto page=Json::parse(web_recent_captures(roots,profile,game_ids,media_bindings,trophies.dump(),36),nullptr,false);
        if(page.is_object()&&page.contains("memories")&&page["memories"].is_array()){
            for(const auto& capture:page["memories"]){
                auto cid=field(capture,"id",240);
                if(cid.empty()||!seen_captures.insert(cid).second)continue;
                Json copy=capture;
                auto gid=field(copy,"gameId",16);
                if(!out.games.contains(gid)){
                    if(auto it=cap_title_to_custom.find(gid);it!=cap_title_to_custom.end())copy["gameId"]=it->second;
                }
                if(auto item=browser_capture(out,copy,out.media);!item.is_null())out.view["captures"].push_back(std::move(item));
            }
        }
    }
    for(const auto& cust_id:custom_ids_for_gallery){
        auto gal=Json::parse(web_custom_gallery(roots,profile,cust_id,12),nullptr,false);
        if(gal.is_object()&&gal.contains("memories")&&gal["memories"].is_array()){
            for(const auto& capture:gal["memories"]){
                auto cid=field(capture,"id",240);
                if(cid.empty()||!seen_captures.insert(cid).second)continue;
                if(auto item=browser_capture(out,capture,out.media);!item.is_null())out.view["captures"].push_back(std::move(item));
            }
        }
    }
    for(const auto& capture:cached["memories"]){
        auto cid=field(capture,"id",240);
        if(cid.empty()||!seen_captures.insert(cid).second)continue;
        if(auto item=browser_capture(out,capture,out.media);!item.is_null())out.view["captures"].push_back(std::move(item));
    }
    std::sort(out.view["captures"].begin(),out.view["captures"].end(),[](const Json& a,const Json& b){
        return field(a,"date",80)>field(b,"date",80);
    });
    if(out.view["captures"].size()>36)out.view["captures"].erase(out.view["captures"].begin()+36,out.view["captures"].end());
    return out;
}
struct CatalogCache {
    Catalog value;
    std::string revision,body,etag;
    std::set<std::string> hidden;
    Clock::time_point due{};
    bool ready=false;
    bool refresh(const Roots& roots,unsigned profile,const Config& settings){
        const auto now=Clock::now();
        if(ready&&now<due&&settings.hidden==hidden)return true;
        due=now+1s;
        const auto base_rev=cached_catalog_revision(profile);
        if(base_rev.empty())return false;
        std::vector<std::string> linked_npwrs;
        auto custom_store=Json::parse(load_custom_games_json(),nullptr,false);
        if(custom_store.is_object()&&custom_store.contains("games")&&custom_store["games"].is_array()){
            for(const auto& g:custom_store["games"]){
                auto n=field(g,"linked_npwr",12);
                if(n.empty())n=field(g,"trophyNpwrId",12);
                if(is_npwr_sv(n))linked_npwrs.push_back(n);
            }
        }
        const auto next=base_rev+"|"+custom_games_revision()+"|"+playtime_overrides_revision()+"|"+ps4_progress_revision()+"|"+portable_catalog_revision()+"|"+web_trophy_state_stamp(roots,profile,linked_npwrs);
        if(ready&&next==revision&&settings.hidden==hidden)return true;
        auto fresh=make_catalog(roots,profile,settings);if(!fresh.ready)return false;
        value=std::move(fresh);revision=next;hidden=settings.hidden;
        body=value.view.dump(-1,' ',false,Json::error_handler_t::replace);
        etag="\""+media_id(body)+"\"";ready=true;return true;
    }
};

std::vector<unsigned char> bmp(const OriginalImage& image,unsigned max_side) {
    if(!image.width||!image.height||image.argb.size()!=static_cast<std::size_t>(image.width)*image.height)return {};
    unsigned side=std::max(image.width,image.height),w=image.width,h=image.height;
    if(side>max_side){w=std::max(1u,w*max_side/side);h=std::max(1u,h*max_side/side);}
    const auto row=(w*3+3)&~3u;
    std::vector<unsigned char> result(54+row*h,0);
    auto write=[&](unsigned offset,unsigned value){for(unsigned i=0;i<4;i++)result[offset+i]=static_cast<unsigned char>(value>>(8*i));};
    result[0]='B';result[1]='M';write(2,result.size());write(10,54);write(14,40);write(18,w);write(22,h);result[26]=1;result[28]=24;
    for(unsigned y=0;y<h;y++)for(unsigned x=0;x<w;x++){
        auto pixel=image.argb[(h-1-y)*image.height/h*image.width+x*image.width/w];
        auto to=54+y*row+x*3;
        result[to]=pixel;result[to+1]=pixel>>8;result[to+2]=pixel>>16;
    }
    return result;
}
struct EncodedImage {
    std::string type,etag;
    std::vector<unsigned char> bytes;
    Clock::time_point used{},expires{};
};
struct ImageCache {
    std::mutex mutex;
    std::map<std::string,EncodedImage> entries;
    std::size_t total=0;
    bool get(const std::string& key,EncodedImage& out){
        std::lock_guard lock(mutex);auto i=entries.find(key);
        if(i==entries.end())return false;
        if(Clock::now()>=i->second.expires){total-=i->second.bytes.size();entries.erase(i);return false;}
        i->second.used=Clock::now();out=i->second;return true;
    }
    void put(const std::string& key,EncodedImage value){
        if(value.bytes.size()>2*1024*1024)return;
        std::lock_guard lock(mutex);
        if(auto old=entries.find(key);old!=entries.end()){total-=old->second.bytes.size();entries.erase(old);}
        while(!entries.empty()&&(total+value.bytes.size()>16*1024*1024||entries.size()>=128)){
            auto oldest=std::min_element(entries.begin(),entries.end(),[](const auto& a,const auto& b){return a.second.used<b.second.used;});
            total-=oldest->second.bytes.size();entries.erase(oldest);
        }
        value.used=Clock::now();value.expires=value.used+30s;total+=value.bytes.size();entries.emplace(key,std::move(value));
    }
};
void image_reply(int fd,const Request& req,const Roots& roots,unsigned profile,const ArtRequest& art,
                 const std::string& pin,const std::string& revision,ImageCache& cache,std::atomic<bool>& cancel) {
    const auto title=art.kind=="mediaThumb"?capture_owner_id(art.key):art.key.substr(0,9);
    const auto permitted=[&]{auto settings=config(profile);return settings.availability==Availability::ready&&settings.pin==pin&&!settings.hidden.contains(title)&&!cancel.load();};
    if(!permitted()){reply(fd,"503 Service Unavailable");return;}
    const auto key=std::to_string(profile)+":"+revision+":"+art.kind+":"+art.key;
    EncodedImage image;
    if(!cache.get(key,image)){
        auto source=read_original_source(roots,profile,art,cancel,2000);
        if(source.bytes.empty()&&art.kind=="cover"){
            OriginalImage saved;
            if(cached_artwork(profile,"cover",art.key,saved,original_image_pixels*4))source={"bmp",bmp(saved,512)};
            else{
                std::vector<unsigned char> pbytes;std::string pfmt,prev;
                if(read_portable_cover(art.key,pbytes,pfmt,prev)&&!pbytes.empty())source={std::move(pfmt),std::move(pbytes)};
            }
        }
        if(source.format=="jxr"||source.bytes.size()>256*1024){
            OriginalImage pixels;bool decoded=false;
            if(source.format=="jxr"){
                std::unique_lock lock(web_jxr,std::defer_lock);const auto until=Clock::now()+4s;
                while(!lock.try_lock()){
                    if(cancel.load()||Clock::now()>=until){reply(fd,"503 Service Unavailable");return;}
                    poll(nullptr,0,40);
                }
                decoded=original_jxr(source.bytes,pixels);
            }else decoded=original_raster(source.bytes,pixels);
            if(decoded){
                auto scaled=bmp(pixels,art.kind=="trophy"?128:art.kind=="cover"?512:384);
                if(!scaled.empty()&&(source.format=="jxr"||scaled.size()<source.bytes.size()))source={"bmp",std::move(scaled)};
            }
            // A browser can still display the original PNG/JPEG if scaling fails.
            // JPEG XR needs a decoded preview, since browsers cannot render it.
            if(source.format=="jxr")source={};
        }
        if(source.bytes.empty()){reply(fd,"404 Not Found");return;}
        image.type=source.format=="bmp"?"image/bmp":mime(source.format);
        image.bytes=std::move(source.bytes);
        const std::string bytes(reinterpret_cast<const char*>(image.bytes.data()),image.bytes.size());
        image.etag="\""+media_id(key+bytes)+"\"";
        if(!permitted()){reply(fd,"503 Service Unavailable");return;}
        cache.put(key,image);
    }
    if(!permitted()){reply(fd,"503 Service Unavailable");return;}
    const auto headers="ETag: "+image.etag+"\r\nVary: Cookie\r\n";
    if(req.header("if-none-match")==image.etag){response_head(fd,"304 Not Modified",image.type.c_str(),0,headers,"private, max-age=0, must-revalidate");return;}
    if(response_head(fd,"200 OK",image.type.c_str(),image.bytes.size(),headers,"private, max-age=0, must-revalidate")&&req.method!="HEAD")
        transmit(fd,image.bytes.data(),image.bytes.size(),Clock::now()+6s);
}
struct ImagePool {
    struct Job {int fd;Request request;const Roots& roots;unsigned profile;ArtRequest art;std::string pin,revision;};
    pthread_mutex_t mutex=PTHREAD_MUTEX_INITIALIZER;
    pthread_cond_t wake=PTHREAD_COND_INITIALIZER;
    std::array<pthread_t,2> workers{};
    unsigned count=0;
    std::deque<Job*> queue;
    std::atomic<bool> stop{false};
    ImageCache cache;
    ImagePool(){
        pthread_attr_t attributes;
        if(pthread_attr_init(&attributes)!=0)return;
        if(pthread_attr_setstacksize(&attributes,1024*1024)==0){
            for(auto& worker:workers){if(pthread_create(&worker,&attributes,run,this)!=0)break;count++;}
        }
        pthread_attr_destroy(&attributes);
    }
    ~ImagePool(){
        pthread_mutex_lock(&mutex);stop=true;
        for(auto* job:queue){close(job->fd);delete job;}queue.clear();pthread_cond_broadcast(&wake);pthread_mutex_unlock(&mutex);
        for(unsigned i=0;i<count;i++)pthread_join(workers[i],nullptr);
        pthread_cond_destroy(&wake);pthread_mutex_destroy(&mutex);
    }
    static void* run(void* pointer){
        auto& pool=*static_cast<ImagePool*>(pointer);
        while(true){
            pthread_mutex_lock(&pool.mutex);
            while(pool.queue.empty()&&!pool.stop)pthread_cond_wait(&pool.wake,&pool.mutex);
            if(pool.stop){pthread_mutex_unlock(&pool.mutex);return nullptr;}
            auto* job=pool.queue.front();pool.queue.pop_front();pthread_mutex_unlock(&pool.mutex);
            {FD fd(job->fd);image_reply(fd.n,job->request,job->roots,job->profile,job->art,job->pin,job->revision,pool.cache,pool.stop);}
            delete job;
        }
    }
    bool start(FD& client,const Request& request,const Roots& roots,unsigned profile,ArtRequest art,const std::string& pin,const std::string& revision){
        pthread_mutex_lock(&mutex);
        if(!count||stop||queue.size()>=64){pthread_mutex_unlock(&mutex);return false;}
        queue.push_back(new Job{std::exchange(client.n,-1),request,roots,profile,std::move(art),pin,revision});
        pthread_cond_signal(&wake);pthread_mutex_unlock(&mutex);return true;
    }
};

bool byte_range(std::string_view range,std::uint64_t size,std::uint64_t& first,std::uint64_t& last) {
    if(!size)return false;
    first=0;last=size-1;
    if(range.empty())return true;
    if(!range.starts_with("bytes="))return false;
    range.remove_prefix(6);auto dash=range.find('-');if(dash==range.npos)return false;
    auto left=range.substr(0,dash),right=range.substr(dash+1);
    if(left.empty()){
        std::uint64_t suffix;if(!numeric(right,suffix)||!suffix)return false;
        first=size-std::min(size,suffix);
    }else{
        if(!numeric(left,first)||first>=size)return false;
        if(!right.empty()){if(!numeric(right,last))return false;last=std::min(last,size-1);}
    }
    return first<=last;
}
// The inherited socket is private to the foreground title. These requests
// are never dispatched from handle(), which serves authenticated LAN clients.
bool local_range(int fd,const Roots& roots,unsigned profile){
    Request req;
    if(!read_request(fd,req)||req.method!="GET"||req.path!="/clip"||!active_profile(profile))return false;
    const auto key=req.header("x-clip");
    if(!valid_video_stream_key(key.data(),key.size()))return false;
    std::uint64_t size=0,first=0,last=0;
    FD file(open_web_capture(roots,profile,key,size));
    const auto until=Clock::now()+2s;
    if(file.n<0||!byte_range(req.header("range"),size,first,last)||last-first>=256*1024){
        constexpr char failed[]="HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\n\r\n";
        return transmit(fd,failed,sizeof failed-1,until);
    }
    auto header="HTTP/1.1 206 Partial Content\r\nContent-Range: bytes "+std::to_string(first)+"-"+
        std::to_string(last)+"/"+std::to_string(size)+"\r\nContent-Length: "+std::to_string(last-first+1)+"\r\n\r\n";
    if(!transmit(fd,header.data(),header.size(),until))return false;
    std::array<unsigned char,transfer_chunk> buffer;
    while(first<=last){
        auto n=pread(file.n,buffer.data(),std::min<std::uint64_t>(buffer.size(),last-first+1),static_cast<off_t>(first));
        if(n<0&&errno==EINTR)continue;
        if(n<=0||!transmit(fd,buffer.data(),n,until))return false;
        first+=n;
    }
    return true;
}
void media_reply(int fd,const Request& req,const Roots& roots,unsigned profile,const std::string& key,const std::string& id,bool download,const std::string& pin,const std::atomic<bool>& stop) {
    std::uint64_t size=0;FD file(open_web_capture(roots,profile,key,size));
    if(file.n<0){reply(fd,"404 Not Found");return;}
    const auto title=capture_owner_id(key);
    auto check=Clock::time_point{};
    const auto allowed=[&]{
        if(stop.load())return false;
        const auto now=Clock::now();
        if(now<check)return true;
        const auto until=now+15s;
        auto settings=config(profile);
        while(settings.availability==Availability::unavailable&&!stop.load()&&Clock::now()<until){poll(nullptr,0,40);settings=config(profile);}
        check=Clock::now()+500ms;
        return settings.availability==Availability::ready&&settings.pin==pin&&!settings.hidden.contains(title);
    };
    if(!allowed()){reply(fd,"503 Service Unavailable");return;}
    std::uint64_t first,last;auto range=req.header("range");
    if(!byte_range(range,size,first,last)){reply(fd,"416 Range Not Satisfiable",{},"text/plain","Content-Range: bytes */"+std::to_string(size)+"\r\n");return;}
    auto suffix=extension(key);std::string headers="Accept-Ranges: bytes\r\n";
    if(!range.empty())headers+="Content-Range: bytes "+std::to_string(first)+"-"+std::to_string(last)+"/"+std::to_string(size)+"\r\n";
    if(download)headers+="Content-Disposition: attachment; filename=\"trofy-"+id+"."+suffix+"\"\r\n";
    if(!response_head(fd,range.empty()?"200 OK":"206 Partial Content",download&&key.starts_with("photo/")?"application/octet-stream":mime(suffix),last-first+1,headers,download?"no-store":"private, max-age=0, must-revalidate")||req.method=="HEAD")return;
    std::array<unsigned char,transfer_chunk> buffer;
    auto until=Clock::now()+5min;
    while(first<=last&&Clock::now()<until&&allowed()){
        auto now=Clock::now();
        auto count=pread(file.n,buffer.data(),std::min<std::uint64_t>(buffer.size(),last-first+1),static_cast<off_t>(first));
        if(count<=0||!transmit(fd,buffer.data(),static_cast<std::size_t>(count),std::min(until,now+20s)))return;
        first+=static_cast<std::size_t>(count);
    }
}
struct TransferPool {
    struct Slot {
        pthread_t thread{};
        bool joinable=false;
        std::atomic<bool> busy{false};
    };
    struct Job {
        Slot& slot;
        const std::atomic<bool>& stop;
        int fd;
        Request request;
        const Roots& roots;
        unsigned profile;
        std::string key,id,pin;
        bool download;
    };
    std::array<Slot,9> slots;
    std::atomic<bool> stop{false};
    ~TransferPool(){stop=true;for(auto& slot:slots)if(slot.joinable)pthread_join(slot.thread,nullptr);}
    bool download_busy()const{return slots.back().busy.load();}
    static void* run(void* value) {
        auto* job=static_cast<Job*>(value);
        {FD socket(job->fd);media_reply(socket.n,job->request,job->roots,job->profile,job->key,job->id,job->download,job->pin,job->stop);}
        auto& slot=job->slot;
        delete job;
        slot.busy=false;
        return nullptr;
    }
    bool start(FD& client,const Request& request,const Roots& roots,unsigned profile,const std::string& key,const std::string& id,bool download,const std::string& pin) {
        for(std::size_t index=0;index<slots.size();++index){
            if(download!=(index==slots.size()-1))continue;
            auto& slot=slots[index];
            if(slot.busy.exchange(true))continue;
            if(slot.joinable){pthread_join(slot.thread,nullptr);slot.joinable=false;}
            const int fd=std::exchange(client.n,-1);
            auto* job=new Job{slot,stop,fd,request,roots,profile,key,id,pin,download};
            if(pthread_create(&slot.thread,nullptr,run,job)!=0){
                delete job;client.n=fd;slot.busy=false;return false;
            }
            slot.joinable=true;
            return true;
        }
        return false;
    }
};
struct GalleryMedia {
    std::map<std::string,std::pair<std::string,std::string>> entries;
    std::deque<std::string> order;
    void add(const std::string& game,const std::map<std::string,std::string>& page){
        for(const auto& [id,key]:page)if(entries.emplace(id,std::pair{game,key}).second)order.push_back(id);
        while(order.size()>2048){entries.erase(order.front());order.pop_front();}
    }
};
void handle(FD& client,const sockaddr_in& peer,const LanAddress& lan,const std::string& authority,unsigned profile,const Roots& roots,SessionState& state,TransferPool& transfers,GalleryMedia& gallery,CatalogCache& cache,ImagePool& images,bool& stop_requested) {
    const int fd=client.n;
    Request req;
    if(!read_request(fd,req)){reply(fd,req.too_large?"413 Payload Too Large":"400 Bad Request");return;}
    if(!state.refresh(profile)||!state.available){reply(fd,"503 Service Unavailable");return;}
    if((peer.sin_addr.s_addr==lan.address||peer.sin_addr.s_addr==htonl(INADDR_LOOPBACK))&&req.path=="/internal/status"&&req.method=="GET"){
        reply(fd,"200 OK",internal_status);return;
    }
    if((peer.sin_addr.s_addr==lan.address||peer.sin_addr.s_addr==htonl(INADDR_LOOPBACK))&&req.path=="/internal/stop"&&req.method=="POST"){
        stop_requested=true;
        reply(fd,"200 OK","STOPPING");return;
    }
    const auto source=peer.sin_addr.s_addr;
    if((source!=htonl(INADDR_LOOPBACK)&&(!private_ipv4(source)||(source&lan.mask)!=(lan.address&lan.mask)))
       ||req.header("host")!=authority||req.header("sec-fetch-site")=="cross-site"){reply(fd,"403 Forbidden");return;}
    if(req.path=="/api/pair"&&req.method=="POST"){pair(fd,req,state,"http://"+authority);return;}
    constexpr std::string_view download_path="/api/download/", ticket_path="/api/download-ticket/", title_path="/api/game-title/", playtime_path="/api/playtime/";
    const bool prepare=req.method=="POST"&&req.path.starts_with(ticket_path);
    const bool rename_game=req.method=="POST"&&req.path.starts_with(title_path);
    const bool playtime_post=is_playtime_post(req.method,req.path);
    const bool custom_post=is_custom_json_post(req.method,req.path)||(is_custom_upload_path(req.path)&&req.method=="POST");
    const bool simple_post=is_simple_json_post(req.method,req.path);
    const bool avatar_post=is_avatar_upload_post(req.method,req.path);
    const bool profile_avatar_mut=is_profile_avatar_mutation(req.method,req.path);
    const bool backup_import=is_backup_import_path(req.method,req.path);
    const bool ps4_progress_post=is_ps4_progress_json_post(req.method,req.path);
    const bool ps4_progress_import=is_ps4_progress_import_post(req.method,req.path);
    const bool any_post=prepare||rename_game||playtime_post||custom_post||simple_post||avatar_post||profile_avatar_mut||backup_import||ps4_progress_post||ps4_progress_import;
    if(any_post&&req.header("origin")!="http://"+authority){reply(fd,"403 Forbidden");return;}
    if(!any_post&&req.method!="GET"&&req.method!="HEAD"){reply(fd,"405 Method Not Allowed");return;}
    const bool head=req.method=="HEAD";
    if(!req.path.starts_with("/api/")){
        for(std::size_t i=0;i<web_asset_count;i++){
            const auto& asset=web_assets[i];
            if(req.path==asset.path){
                if(response_head(fd,"200 OK",asset.type,asset.size)&&!head)transmit(fd,asset.bytes,asset.size,Clock::now()+4s);
                return;
            }
        }
        reply(fd,"404 Not Found");return;
    }
    const auto ticket_at=req.path.starts_with(download_path)?req.path.find("?ticket="):req.path.npos;
    const auto query=req.path.find('?');
    const bool is_profile_av_path=req.path.starts_with("/api/profile-avatar");
    const bool is_image_route=req.path.starts_with("/api/cover/")||req.path.starts_with("/api/background/")||req.path.starts_with("/api/preview/")||req.path.starts_with("/api/trophy/")||req.path.starts_with("/api/wrapped-avatar")||is_profile_av_path;
    const bool valid_ver=query!=req.path.npos&&query+11==req.path.size()&&(req.path.starts_with("/api/cover/")||req.path.starts_with("/api/background/")||req.path.starts_with("/api/wrapped-avatar")||is_profile_av_path)
        &&req.path.substr(query,3)=="?v="&&hex(std::string_view(req.path).substr(query+3),8);
    const bool image_retry=is_image_route&&(req.path.ends_with("?image_retry=1")||req.path.ends_with("?image_retry=2")||valid_ver);
    const auto resource=req.path.substr(0,image_retry?query:ticket_at);
    const auto slash=resource.rfind('/');
    const auto path=resource.substr(0,slash),id=resource.substr(slash+1);
    const bool authorized=ticket_at==req.path.npos?state.valid_cookie(req.header("cookie"))
        :state.valid_download(req.path.substr(ticket_at+8),id);
    if(!authorized){reply(fd,"401 Unauthorized");return;}
    if(!cache.refresh(roots,profile,state.current)){reply(fd,"503 Service Unavailable");return;}
    auto& catalog=cache.value;
    if(req.path=="/api/preferences"&&req.method=="GET"){
        reply(fd,"200 OK",load_global_preferences_json(),"application/json",state.renew_cookie(req.header("cookie")));
        return;
    }
    if(req.path=="/api/preferences"&&req.method=="POST"){
        const auto cookie_hdr=state.renew_cookie(req.header("cookie"));
        std::string saved;
        const int rc=save_global_preferences(profile,req.body,saved);
        if(rc==200){cache.ready=false;cache.revision.clear();reply(fd,"200 OK",saved,"application/json",cookie_hdr);}
        else reply(fd,rc==400?"400 Bad Request":"500 Internal Server Error","{}","application/json",cookie_hdr);
        return;
    }
    if(req.path=="/api/wrapped-profile"&&req.method=="GET"){
        reply(fd,"200 OK",load_wrapped_profile_json(),"application/json",state.renew_cookie(req.header("cookie")));
        return;
    }
    if(req.path=="/api/wrapped-profile"&&req.method=="POST"){
        const auto cookie_hdr=state.renew_cookie(req.header("cookie"));
        std::string saved;
        const int rc=save_wrapped_profile(req.body,saved);
        reply(fd,rc==200?"200 OK":rc==400?"400 Bad Request":"500 Internal Server Error",rc==200?saved:"{}","application/json",cookie_hdr);
        return;
    }
    if(resource=="/api/wrapped-avatar"&&(req.method=="GET"||req.method=="HEAD")){
        std::vector<unsigned char> bytes;std::string fmt,rev;
        if(!read_wrapped_avatar(bytes,fmt,rev)||bytes.empty()){reply(fd,"404 Not Found");return;}
        const std::string etag="\""+media_id(rev)+"\"";
        const std::string hdrs="ETag: "+etag+"\r\n"+state.renew_cookie(req.header("cookie"));
        if(req.header("if-none-match")==etag){response_head(fd,"304 Not Modified",mime(fmt),0,hdrs,"private, max-age=0, must-revalidate");return;}
        if(response_head(fd,"200 OK",mime(fmt),bytes.size(),hdrs,"private, max-age=0, must-revalidate")&&!head)
            transmit(fd,bytes.data(),bytes.size(),Clock::now()+6s);
        return;
    }
    if(avatar_post){
        const auto cookie_hdr=state.renew_cookie(req.header("cookie"));
        std::string fname;
        const int rc=save_wrapped_avatar(reinterpret_cast<const unsigned char*>(req.body.data()),req.body.size(),fname);
        if(rc==200)reply(fd,"200 OK",Json{{"avatarFile",fname}}.dump(-1,' ',false,Json::error_handler_t::replace),"application/json",cookie_hdr);
        else reply(fd,rc==413?"413 Payload Too Large":rc==415?"415 Unsupported Media Type":rc==507?"507 Insufficient Storage":rc==400?"400 Bad Request":"500 Internal Server Error","{}","application/json",cookie_hdr);
        return;
    }
    if(is_profile_av_path){
        const auto cookie_hdr=state.renew_cookie(req.header("cookie"));
        std::string explicit_key;bool is_meta=false;
        if(!parse_profile_avatar_route(resource,explicit_key,is_meta)){reply(fd,"400 Bad Request","{}","application/json",cookie_hdr);return;}
        const std::string pkey=explicit_key.empty()?profile_avatar_key(profile):explicit_key;
        if(!valid_profile_key(pkey)){reply(fd,"400 Bad Request","{}","application/json",cookie_hdr);return;}
        if(is_meta&&(req.method=="GET"||req.method=="HEAD")){
            const auto rev=profile_avatar_revision(pkey);
            const auto body=Json{{"profileKey",pkey},{"hasAvatar",!rev.empty()},{"rev",rev},{"url",explicit_key.empty()?"/api/profile-avatar":"/api/profile-avatar/"+pkey}}.dump(-1,' ',false,Json::error_handler_t::replace);
            if(head)response_head(fd,"200 OK","application/json",body.size(),cookie_hdr,"private, no-store");
            else reply(fd,"200 OK",body,"application/json",cookie_hdr);
            return;
        }
        if(req.method=="GET"||req.method=="HEAD"){
            std::vector<unsigned char> bytes;std::string fmt,rev;
            if(!read_profile_avatar(pkey,bytes,fmt,rev)||bytes.empty()){reply(fd,"404 Not Found","{}","application/json",cookie_hdr);return;}
            const std::string etag="\""+media_id(rev)+"\"";
            const std::string hdrs="ETag: "+etag+"\r\nX-Avatar-Rev: "+media_id(rev)+"\r\n"+cookie_hdr;
            if(req.header("if-none-match")==etag){response_head(fd,"304 Not Modified",mime(fmt),0,hdrs,"private, max-age=0, must-revalidate");return;}
            if(response_head(fd,"200 OK",mime(fmt),bytes.size(),hdrs,"private, max-age=0, must-revalidate")&&!head)
                transmit(fd,bytes.data(),bytes.size(),Clock::now()+6s);
            return;
        }
        if(req.method=="POST"||req.method=="PUT"){
            std::string fname,rev;
            const int rc=save_profile_avatar(pkey,reinterpret_cast<const unsigned char*>(req.body.data()),req.body.size(),fname,rev);
            if(rc==200){
                if(pkey==profile_avatar_key(profile))avatar_event='A';
                const auto body=Json{{"profileKey",pkey},{"filename",fname},{"rev",rev},{"hasAvatar",true}}.dump(-1,' ',false,Json::error_handler_t::replace);
                reply(fd,"200 OK",body,"application/json",cookie_hdr);
            }else{
                reply(fd,rc==413?"413 Payload Too Large":rc==415?"415 Unsupported Media Type":rc==507?"507 Insufficient Storage":rc==400?"400 Bad Request":"500 Internal Server Error","{}","application/json",cookie_hdr);
            }
            return;
        }
        if(req.method=="DELETE"){
            const int rc=delete_profile_avatar(pkey);
            if(rc==200&&pkey==profile_avatar_key(profile))avatar_event='D';
            if(rc==200)reply(fd,"200 OK",Json{{"profileKey",pkey},{"removed",true},{"hasAvatar",false}}.dump(-1,' ',false,Json::error_handler_t::replace),"application/json",cookie_hdr);
            else reply(fd,"500 Internal Server Error","{}","application/json",cookie_hdr);
            return;
        }
        reply(fd,"405 Method Not Allowed","{}","application/json",cookie_hdr);
        return;
    }
    if(req.path=="/api/backup/export"&&req.method=="GET"){
        std::vector<BackupFileEntry> files;
        if(!collect_backup_files(profile,files)){reply(fd,"500 Internal Server Error");return;}
        std::size_t running_bytes=0;
        for(const auto& f:files)running_bytes+=f.bytes.size();
        constexpr std::size_t max_bundle_bytes=60*1024*1024;
        constexpr std::size_t max_cover_bytes=256*1024;
        constexpr std::size_t max_covers_total=34*1024*1024;
        std::size_t covers_total=0;
        unsigned native_count=0,custom_count=0,trophy_snap_count=0,cover_count=0;
        bool has_prefs=false,has_wrapped=false;
        for(const auto& f:files){
            if(f.path=="preferences.json"||f.path=="profile_preferences.json")has_prefs=true;
            if(f.path=="wrapped_profile.json"||f.path.starts_with("wrapped_avatar."))has_wrapped=true;
            if(f.path.starts_with("custom_covers/"))++cover_count;
            if(f.path=="custom_games.json"){
                auto cj=Json::parse(f.bytes.begin(),f.bytes.end(),nullptr,false);
                if(cj.is_object()&&cj.contains("games")&&cj["games"].is_array())custom_count=static_cast<unsigned>(cj["games"].size());
            }
        }
        auto push_entry=[&](std::string path,std::vector<unsigned char> bytes)->bool{
            if(bytes.empty()||bytes.size()>4*1024*1024||running_bytes+bytes.size()>max_bundle_bytes)return false;
            running_bytes+=bytes.size();
            files.push_back({std::move(path),std::move(bytes)});
            return true;
        };
        auto pack_cover=[&](const std::string& tid)->std::string{
            if(covers_total>=max_covers_total||running_bytes+max_cover_bytes>max_bundle_bytes)return {};
            std::atomic<bool> cancel{false};
            auto src=read_original_source(roots,profile,{"cover",tid},cancel,800);
            std::string ext;
            std::vector<unsigned char> out_bytes;
            if(!src.bytes.empty()&&(src.format=="jpg"||src.format=="jpeg"||src.format=="png"||src.format=="webp")&&src.bytes.size()<=max_cover_bytes){
                ext=(src.format=="jpeg")?"jpg":src.format;
                out_bytes=std::move(src.bytes);
            }else{
                OriginalImage img;
                bool ok=false;
                if(!src.bytes.empty()&&src.format!="jxr")ok=original_raster(src.bytes,img);
                if(!ok)ok=cached_artwork(profile,"cover",tid,img,original_image_pixels*4);
                if(ok&&img.width>0&&img.height>0){
                    constexpr unsigned max_side=192;
                    unsigned w=img.width,h=img.height;
                    if(std::max(w,h)>max_side){
                        const unsigned side=std::max(w,h);
                        w=std::max(1u,w*max_side/side);
                        h=std::max(1u,h*max_side/side);
                    }
                    OriginalImage thumb;thumb.width=w;thumb.height=h;thumb.opaque=true;thumb.argb.resize(std::size_t(w)*h);
                    for(unsigned y=0;y<h;++y)for(unsigned x=0;x<w;++x){
                        thumb.argb[std::size_t(y)*w+x]=img.argb[std::size_t(y*img.height/h)*img.width+(x*img.width/w)];
                    }
                    std::vector<unsigned char> png;
                    png.reserve(static_cast<std::size_t>(web_png_size(thumb)));
                    if(write_web_png(thumb,[&](const void* p,std::size_t n){
                        if(png.size()+n>max_cover_bytes)return false;
                        const auto* cp=static_cast<const unsigned char*>(p);
                        png.insert(png.end(),cp,cp+n);
                        return true;
                    })){
                        ext="png";
                        out_bytes=std::move(png);
                    }
                }
            }
            if(out_bytes.empty()||ext.empty()||covers_total+out_bytes.size()>max_covers_total)return {};
            const std::string path="portable_covers/"+tid+"."+ext;
            if(!push_entry(path,std::move(out_bytes)))return {};
            covers_total+=files.back().bytes.size();
            ++cover_count;
            return path;
        };
        std::set<std::string> saved_trophy_keys;
        auto save_trophy_snapshot=[&](const std::string& safe_key,const Json& game_summary,const Json& trophy_list)->std::string{
            if(safe_key.empty()||!trophy_list.is_array()||trophy_list.empty())return {};
            const std::string path="portable_trophies/"+safe_key+".json";
            if(saved_trophy_keys.contains(safe_key))return path;
            Json normalized=Json::array();
            for(const auto& tr:trophy_list){
                if(!tr.is_object())continue;
                Json row={
                    {"id",field(tr,"id",32)},
                    {"name",field(tr,"title",200)},
                    {"detail",field(tr,"description",1000)},
                    {"grade",field(tr,"tier",16)},
                    {"unlocked",flag(tr,"earned")&&flag(tr,"stateKnown",true)},
                    {"hidden",flag(tr,"hidden")}
                };
                const auto when=field(tr,"earnedAt",40);
                if(!when.empty())row["unlockTimestamp"]=when;
                normalized.push_back(std::move(row));
            }
            if(normalized.empty())return {};
            auto dump=Json{{"schemaVersion",2},{"summary",game_summary},{"trophies",std::move(normalized)}}.dump(-1,' ',false,Json::error_handler_t::replace);
            if(dump.size()>1024*1024)return {};
            std::vector<unsigned char> bytes(dump.begin(),dump.end());
            if(!push_entry(path,std::move(bytes)))return {};
            saved_trophy_keys.insert(safe_key);
            ++trophy_snap_count;
            return path;
        };
        // Build portable_catalog_snapshot.json from the live catalog view
        auto live_cfg=config(profile);
        auto live_cat=make_catalog(roots,profile,live_cfg);
        if(live_cat.ready&&live_cat.view.is_object()&&live_cat.view.contains("games")&&live_cat.view["games"].is_array()){
            std::map<std::string,Json> trophies_by_game;
            if(live_cat.view.contains("trophies")&&live_cat.view["trophies"].is_array()){
                for(const auto& tr:live_cat.view["trophies"]){
                    auto gid=field(tr,"gameId",9);
                    if(!gid.empty())trophies_by_game[gid].push_back(tr);
                }
            }
            Json snap_games=Json::array();
            for(const auto& g:live_cat.view["games"]){
                auto gid=field(g,"id",9);
                const bool is_custom=flag(g,"custom");
                const unsigned earned=static_cast<unsigned>(number(g,"earned",100000));
                const unsigned total=static_cast<unsigned>(number(g,"total",100000));
                const unsigned pct=total>0?static_cast<unsigned>((earned*100u)/total):0u;
                const Json tc=(g.contains("trophyCounts")&&g["trophyCounts"].is_object())?g["trophyCounts"]:Json::object();
                Json tsum={
                    {"platinum",number(tc,"platinum",100000)},
                    {"gold",number(tc,"gold",100000)},
                    {"silver",number(tc,"silver",100000)},
                    {"bronze",number(tc,"bronze",100000)},
                    {"earned",earned},
                    {"total",total},
                    {"progressPercent",pct},
                    {"platinumEarned",flag(g,"platinum")},
                    {"trophiesKnown",flag(g,"trophiesKnown",total>0)},
                    {"unknownTrophies",number(g,"unknownTrophies",100000)},
                    {"hiddenCount",number(g,"hiddenCount",100000)}
                };
                if(is_custom){
                    auto npwr=field(g,"linked_npwr",12);
                    if(!npwr.empty()&&trophies_by_game.contains(gid)){
                        (void)save_trophy_snapshot(npwr,tsum,trophies_by_game[gid]);
                    }
                    continue;
                }
                if(!real_game_id(gid))continue;
                std::string npwr;
                if(auto it=live_cat.bindings.find(gid);it!=live_cat.bindings.end())npwr=it->second;
                std::string tkey=!npwr.empty()?npwr:gid;
                std::string tfile;
                if(trophies_by_game.contains(gid)){
                    tfile=save_trophy_snapshot(tkey,tsum,trophies_by_game[gid]);
                }else if(!npwr.empty()&&!roots.states.empty()&&!roots.definitions.empty()){
                    auto fetched=Json::parse(web_linked_trophies(roots,profile,npwr,gid),nullptr,false);
                    if(fetched.is_object()&&fetched.contains("trophies")&&fetched["trophies"].is_array()){
                        tfile=save_trophy_snapshot(tkey,tsum,fetched["trophies"]);
                    }
                }
                std::string cfile=pack_cover(gid);
                const std::int64_t mins=static_cast<std::int64_t>(std::max(0.0,number(g,"hours",1e6)*60.0));
                Json sitem={
                    {"title",field(g,"title",120)},
                    {"platform",field(g,"platform",4)},
                    {"originalTitleId",gid},
                    {"npCommId",npwr},
                    {"minutes",mins},
                    {"lastPlayed",field(g,"lastPlayed",40)},
                    {"genre",field(g,"genre",60)},
                    {"description",field(g,"description",400)},
                    {"trophySummary",std::move(tsum)}
                };
                if(!cfile.empty())sitem["coverFile"]=cfile;
                if(!tfile.empty())sitem["trophyFile"]=tfile;
                snap_games.push_back(std::move(sitem));
                ++native_count;
            }
            if(!snap_games.empty()){
                auto sdump=Json{{"schemaVersion",2},{"games",std::move(snap_games)}}.dump(-1,' ',false,Json::error_handler_t::replace);
                if(sdump.size()<=2*1024*1024){
                    (void)push_entry("portable_catalog_snapshot.json",std::vector<unsigned char>(sdump.begin(),sdump.end()));
                }
            }
        }
        auto sha_hex=[](const unsigned char* data,std::size_t n){
            SHA256_CTX ctx;unsigned char h[32];sha256_init(&ctx);sha256_update(&ctx,data,n);sha256_final(&ctx,h);return hex_bytes(h,32);
        };
        Json manifest_files=Json::array();
        for(const auto& f:files){
            manifest_files.push_back({{"path",f.path},{"size",f.bytes.size()},{"sha256",sha_hex(f.bytes.data(),f.bytes.size())}});
        }
        const auto now_t=std::time(nullptr);struct tm gmt{};gmtime_r(&now_t,&gmt);
        char date_str[16]{};if(!std::strftime(date_str,sizeof date_str,"%Y-%m-%d",&gmt))std::memcpy(date_str,"backup",7);
        const std::string manifest=Json{
            {"format",2},
            {"app","Play Hub"},
            {"author","flamer"},
            {"createdAt",std::string(date_str)},
            {"summary",{
                {"nativeGames",native_count},
                {"customGames",custom_count},
                {"trophySnapshots",trophy_snap_count},
                {"covers",cover_count},
                {"hasPreferences",has_prefs},
                {"hasWrappedProfile",has_wrapped}
            }},
            {"files",std::move(manifest_files)}
        }.dump(-1,' ',false,Json::error_handler_t::replace);
        std::uint64_t total_len=8+4+4+manifest.size()+32;
        for(const auto& f:files)total_len+=f.bytes.size();
        const std::string extra="Content-Disposition: attachment; filename=\"playhub-backup-"+std::string(date_str)+".phbak\"\r\n"+state.renew_cookie(req.header("cookie"));
        if(!response_head(fd,"200 OK","application/octet-stream",total_len,extra))return;
        SHA256_CTX total_hash;sha256_init(&total_hash);
        const auto write_part=[&](const void* ptr,std::size_t n){
            sha256_update(&total_hash,static_cast<const BYTE*>(ptr),n);
            return transmit(fd,ptr,n,Clock::now()+30s);
        };
        const char magic[8]={'T','R','O','F','Y','B','A','K'};
        const std::uint32_t ver=2;
        const std::uint32_t mlen=static_cast<std::uint32_t>(manifest.size());
        unsigned char header_buf[16];
        std::memcpy(header_buf,magic,8);
        for(int i=0;i<4;++i)header_buf[8+i]=static_cast<unsigned char>((ver>>(i*8))&0xFF);
        for(int i=0;i<4;++i)header_buf[12+i]=static_cast<unsigned char>((mlen>>(i*8))&0xFF);
        if(!write_part(header_buf,16)||!write_part(manifest.data(),manifest.size()))return;
        for(const auto& f:files){if(!f.bytes.empty()&&!write_part(f.bytes.data(),f.bytes.size()))return;}
        unsigned char digest[32];sha256_final(&total_hash,digest);
        (void)transmit(fd,digest,32,Clock::now()+10s);
        return;
    }
    if(backup_import){
        const auto cookie_hdr=state.renew_cookie(req.header("cookie"));
        const bool replace_mode=req.path.ends_with("?mode=replace");
        const auto& raw=req.body;
        if(raw.size()<16+32||std::memcmp(raw.data(),"TROFYBAK",8)!=0){
            reply(fd,"400 Bad Request","{\"error\":\"Invalid backup header\"}","application/json",cookie_hdr);return;
        }
        auto read_le32=[&](std::size_t off){
            return std::uint32_t(static_cast<unsigned char>(raw[off]))
                |(std::uint32_t(static_cast<unsigned char>(raw[off+1]))<<8)
                |(std::uint32_t(static_cast<unsigned char>(raw[off+2]))<<16)
                |(std::uint32_t(static_cast<unsigned char>(raw[off+3]))<<24);
        };
        const std::uint32_t ver=read_le32(8);
        const std::uint32_t mlen=read_le32(12);
        if((ver!=1&&ver!=2)||mlen==0||mlen>1024*1024||16+std::size_t(mlen)+32>raw.size()){
            reply(fd,"400 Bad Request","{\"error\":\"Invalid backup manifest bounds\"}","application/json",cookie_hdr);return;
        }
        // Verify trailing whole-bundle SHA-256 before parsing/modifying disk.
        SHA256_CTX check_ctx;unsigned char computed[32];
        sha256_init(&check_ctx);
        sha256_update(&check_ctx,reinterpret_cast<const BYTE*>(raw.data()),raw.size()-32);
        sha256_final(&check_ctx,computed);
        if(std::memcmp(computed,raw.data()+raw.size()-32,32)!=0){
            reply(fd,"400 Bad Request","{\"error\":\"Backup integrity check failed\"}","application/json",cookie_hdr);return;
        }
        auto manifest=Json::parse(raw.data()+16,raw.data()+16+mlen,nullptr,false);
        if(!manifest.is_object()||!manifest.contains("files")||!manifest["files"].is_array()||manifest["files"].size()>4096){
            reply(fd,"400 Bad Request","{\"error\":\"Invalid backup manifest\"}","application/json",cookie_hdr);return;
        }
        std::vector<BackupFileEntry> entries;
        std::size_t offset=16+mlen;
        const std::size_t end_off=raw.size()-32;
        for(const auto& item:manifest["files"]){
            auto fpath=field(item,"path",140);
            auto fsha=field(item,"sha256",64);
            if(!item.contains("size")||!item["size"].is_number_unsigned()||fpath.empty()||!hex(fsha,64)){
                reply(fd,"400 Bad Request","{\"error\":\"Malformed backup entry\"}","application/json",cookie_hdr);return;
            }
            const std::uint64_t fsz=item["size"].get<std::uint64_t>();
            if(fsz==0||fsz>4*1024*1024||offset+fsz>end_off){
                reply(fd,"400 Bad Request","{\"error\":\"Backup entry out of bounds\"}","application/json",cookie_hdr);return;
            }
            SHA256_CTX fctx;unsigned char fhash[32];
            sha256_init(&fctx);
            sha256_update(&fctx,reinterpret_cast<const BYTE*>(raw.data()+offset),static_cast<std::size_t>(fsz));
            sha256_final(&fctx,fhash);
            if(hex_bytes(fhash,32)!=fsha){
                reply(fd,"400 Bad Request","{\"error\":\"Backup file checksum mismatch\"}","application/json",cookie_hdr);return;
            }
            BackupFileEntry entry;
            entry.path=std::move(fpath);
            entry.bytes.assign(reinterpret_cast<const unsigned char*>(raw.data()+offset),reinterpret_cast<const unsigned char*>(raw.data()+offset+fsz));
            entries.push_back(std::move(entry));
            offset+=static_cast<std::size_t>(fsz);
        }
        if(offset!=end_off){
            reply(fd,"400 Bad Request","{\"error\":\"Unexpected trailing backup bytes\"}","application/json",cookie_hdr);return;
        }
        std::string summary;
        const int rc=apply_backup_files(profile,entries,replace_mode,summary);
        if(rc==200){cache.ready=false;cache.revision.clear();reply(fd,"200 OK",summary,"application/json",cookie_hdr);}
        else reply(fd,rc==400?"400 Bad Request":"500 Internal Server Error","{\"error\":\"Backup restore failed\"}","application/json",cookie_hdr);
        return;
    }
    if(req.path=="/api/catalog"){
        const auto headers="ETag: "+cache.etag+"\r\n"+state.renew_cookie(req.header("cookie"));
        if(req.header("if-none-match")==cache.etag){response_head(fd,"304 Not Modified","application/json",0,headers);return;}
        if(response_head(fd,"200 OK","application/json",cache.body.size(),headers)&&!head)transmit(fd,cache.body.data(),cache.body.size(),Clock::now()+4s);
        return;
    }
    if(req.path=="/api/trophy-sets"&&req.method=="GET"){
        const auto body=web_trophy_sets(roots,profile);
        reply(fd,"200 OK",body,"application/json",state.renew_cookie(req.header("cookie")));
        return;
    }
    if(req.path=="/api/console-titles"&&req.method=="GET"){
        const auto body=web_console_titles(roots,profile);
        reply(fd,"200 OK",body,"application/json",state.renew_cookie(req.header("cookie")));
        return;
    }
    if(req.path=="/api/ps4-progress"&&req.method=="GET"){
        reply(fd,"200 OK",load_ps4_progress_json(),"application/json",state.renew_cookie(req.header("cookie")));
        return;
    }
    if(ps4_progress_post){
        const auto cookie_hdr=state.renew_cookie(req.header("cookie"));
        constexpr std::string_view p4_prefix="/api/ps4-progress/";
        const auto npwr=std::string(std::string_view(req.path).substr(p4_prefix.size()));
        std::string saved;
        const int rc=save_ps4_progress_set(npwr,req.body,saved);
        if(rc==200){cache.ready=false;cache.revision.clear();reply(fd,"200 OK",saved,"application/json",cookie_hdr);}
        else reply(fd,rc==400?"400 Bad Request":"500 Internal Server Error","{}","application/json",cookie_hdr);
        return;
    }
    if(ps4_progress_import){
        const auto cookie_hdr=state.renew_cookie(req.header("cookie"));
        constexpr std::string_view p4_prefix="/api/ps4-progress/";
        constexpr std::string_view p4_suffix="/import-db";
        const auto npwr=std::string(std::string_view(req.path).substr(p4_prefix.size(),req.path.size()-p4_prefix.size()-p4_suffix.size()));
        std::string tmp_path;
        const int wrc=write_ps4_import_temp(reinterpret_cast<const unsigned char*>(req.body.data()),req.body.size(),tmp_path);
        if(wrc!=200){
            reply(fd,wrc==415?"415 Unsupported Media Type":wrc==507?"507 Insufficient Storage":wrc==400?"400 Bad Request":"500 Internal Server Error",
                  "{\"error\":\"Invalid SQLite database upload\"}","application/json",cookie_hdr);
            return;
        }
        const std::string parsed_raw=web_parse_uploaded_ps4_db(roots,profile,npwr,tmp_path);
        remove_ps4_import_temp();
        auto parsed=Json::parse(parsed_raw,nullptr,false);
        if(!parsed.is_object()||!parsed.contains("earnedIds")){
            reply(fd,"404 Not Found","{\"error\":\"NPWR trophy progress not found in uploaded trophy_local.db\"}","application/json",cookie_hdr);
            return;
        }
        std::string saved;
        const int src=save_ps4_progress_set(npwr,parsed_raw,saved);
        if(src==200){
            cache.ready=false;cache.revision.clear();
            auto resp=Json::parse(saved,nullptr,false);
            if(resp.is_object()){
                resp["earned"]=parsed.value("earned",0);
                resp["total"]=parsed.value("total",0);
                reply(fd,"200 OK",resp.dump(-1,' ',false,Json::error_handler_t::replace),"application/json",cookie_hdr);
            }else{
                reply(fd,"200 OK",saved,"application/json",cookie_hdr);
            }
        }else{
            reply(fd,src==400?"400 Bad Request":"500 Internal Server Error","{}","application/json",cookie_hdr);
        }
        return;
    }
    if(playtime_post){
        const auto pid=std::string(std::string_view(req.path).substr(playtime_path.size()));
        const auto cookie_hdr=state.renew_cookie(req.header("cookie"));
        if(!game_id(pid)||!catalog.games.contains(pid)){reply(fd,"404 Not Found","{}","application/json",cookie_hdr);return;}
        auto payload=Json::parse(req.body,nullptr,false);
        if(!payload.is_object()){reply(fd,"400 Bad Request","{}","application/json",cookie_hdr);return;}
        const bool reset=flag(payload,"reset",false);
        std::int64_t mins=0;
        if(!reset){
            if(!payload.contains("minutes")||!payload["minutes"].is_number()){reply(fd,"400 Bad Request","{}","application/json",cookie_hdr);return;}
            const double raw=payload["minutes"].get<double>();
            if(raw<0||raw>6000000){reply(fd,"400 Bad Request","{}","application/json",cookie_hdr);return;}
            mins=static_cast<std::int64_t>(raw+0.5);
        }
        std::int64_t saved_mins=0;
        const int rc=set_playtime_override(pid,mins,reset,saved_mins);
        if(rc!=200){
            reply(fd,rc==404?"404 Not Found":rc==400?"400 Bad Request":"500 Internal Server Error","{}","application/json",cookie_hdr);
            return;
        }
        cache.ready=false;cache.revision.clear();
        const auto body=Json{
            {"id",pid},{"minutes",saved_mins},{"hours",static_cast<double>(saved_mins)/60.0},
            {"timeKnown",reset?!is_custom_id_sv(pid):true},{"playtimeOverridden",!reset&&real_game_id(pid)},{"reset",reset}
        }.dump(-1,' ',false,Json::error_handler_t::replace);
        reply(fd,"200 OK",body,"application/json",cookie_hdr);
        return;
    }
    if(req.path=="/api/custom-games"&&req.method=="GET"){
        const auto body=load_custom_games_json();
        reply(fd,"200 OK",body,"application/json",state.renew_cookie(req.header("cookie")));
        return;
    }
    if(custom_post){
        const auto cookie_hdr=state.renew_cookie(req.header("cookie"));
        auto status_for=[](int rc)->const char*{
            if(rc==201)return "201 Created";
            if(rc==200)return "200 OK";
            if(rc==400)return "400 Bad Request";
            if(rc==404)return "404 Not Found";
            if(rc==409)return "409 Conflict";
            if(rc==413)return "413 Payload Too Large";
            if(rc==415)return "415 Unsupported Media Type";
            if(rc==507)return "507 Insufficient Storage";
            return "500 Internal Server Error";
        };
        if(req.path=="/api/custom-games"){
            std::string created;
            const int rc=create_custom_game(req.body,created);
            if(rc==201){cache.ready=false;cache.revision.clear();}
            reply(fd,status_for(rc),rc==201?created:"{}","application/json",cookie_hdr);
            return;
        }
        if(req.path=="/api/custom-games/reorder"){
            std::string updated;
            const int rc=reorder_custom_games(req.body,updated);
            if(rc==200){cache.ready=false;cache.revision.clear();}
            reply(fd,status_for(rc),rc==200?updated:"{}","application/json",cookie_hdr);
            return;
        }
        constexpr std::string_view cg_prefix="/api/custom-games/";
        const auto rest=std::string_view(req.path).substr(cg_prefix.size());
        const auto cid=std::string(rest.substr(0,9));
        const auto tail=rest.substr(9);
        if(tail.empty()){
            std::string updated;
            const int rc=update_custom_game(cid,req.body,updated);
            if(rc==200){cache.ready=false;cache.revision.clear();}
            reply(fd,status_for(rc),rc==200?updated:"{}","application/json",cookie_hdr);
            return;
        }
        if(tail=="/delete"){
            const int rc=delete_custom_game(cid);
            if(rc==200){cache.ready=false;cache.revision.clear();}
            reply(fd,status_for(rc),rc==200?"{\"deleted\":true}":"{}","application/json",cookie_hdr);
            return;
        }
        if(tail=="/upload-gallery"){
            std::string fname;
            const int rc=save_custom_gallery_image(cid,reinterpret_cast<const unsigned char*>(req.body.data()),req.body.size(),fname);
            if(rc==200){
                cache.ready=false;cache.revision.clear();
                reply(fd,"200 OK",Json{{"id",cid},{"file",fname}}.dump(-1,' ',false,Json::error_handler_t::replace),"application/json",cookie_hdr);
            }else{
                reply(fd,status_for(rc),"{}","application/json",cookie_hdr);
            }
            return;
        }
        if(tail=="/upload-cover"||tail=="/upload-background"){
            const std::string kind=tail=="/upload-cover"?"cover":"background";
            std::string fname;
            const int rc=save_custom_media(cid,kind,reinterpret_cast<const unsigned char*>(req.body.data()),req.body.size(),fname);
            if(rc==200){
                cache.ready=false;cache.revision.clear();
                const auto body=Json{{"id",cid},{"kind",kind},{"file",fname}}.dump(-1,' ',false,Json::error_handler_t::replace);
                reply(fd,"200 OK",body,"application/json",cookie_hdr);
            }else{
                reply(fd,status_for(rc),"{}","application/json",cookie_hdr);
            }
            return;
        }
        reply(fd,"404 Not Found");return;
    }
    if(rename_game){
        if(!real_game_id(id)||!catalog.games.contains(id)){reply(fd,"404 Not Found");return;}
        auto payload=Json::parse(req.body,nullptr,false);
        if(!payload.is_object()||!payload.contains("title")||!payload["title"].is_string()){reply(fd,"400 Bad Request");return;}
        std::string saved_title;
        const int rc=rename_game_title(profile,id,payload["title"].get<std::string>(),saved_title);
        if(rc==403){reply(fd,"403 Forbidden");return;}
        if(rc==404){reply(fd,"404 Not Found");return;}
        if(rc==400){reply(fd,"400 Bad Request");return;}
        if(rc!=200){reply(fd,"503 Service Unavailable");return;}
        cache.ready=false;
        cache.revision.clear();
        const auto body=Json{{"id",id},{"title",saved_title},{"titleEditable",true}}.dump(-1,' ',false,Json::error_handler_t::replace);
        reply(fd,"200 OK",body,"application/json",state.renew_cookie(req.header("cookie")));
        return;
    }
    constexpr std::string_view game_media="/api/game-media/";
    if(!head&&req.path.starts_with(game_media)){
        auto query=req.path.find("?after=",game_media.size());
        auto game=req.path.substr(game_media.size(),query==req.path.npos?query:query-game_media.size());
        const bool unlinked=game=="_unlinked";
        if(!unlinked&&!catalog.games.contains(game)){reply(fd,"404 Not Found");return;}
        auto raw_cursor=query==req.path.npos?std::string{}:req.path.substr(query+7);
        std::string cursor;
        if(raw_cursor.size()<=96){
            for(std::size_t i=0;i<raw_cursor.size();++i){
                if(raw_cursor[i]=='%'&&i+2<raw_cursor.size()&&raw_cursor[i+1]=='2'&&(raw_cursor[i+2]=='F'||raw_cursor[i+2]=='f')){
                    cursor.push_back('/');i+=2;
                }else cursor.push_back(raw_cursor[i]);
            }
        }
        if(raw_cursor.size()>96||cursor.size()>64||cursor.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-_/")!=cursor.npos){
            reply(fd,"400 Bad Request");return;
        }
        Json page;
        if(unlinked){
            std::set<std::string> excluded=catalog.games;
            excluded.insert(state.current.hidden.begin(),state.current.hidden.end());
            page=Json::parse(web_unlinked_captures(roots,profile,excluded,cursor,36),nullptr,false);
        }else if(is_custom_id_sv(game)){
            auto linked_it=catalog.capture_links.find(game);
            const std::string linked_title=linked_it!=catalog.capture_links.end()?linked_it->second:std::string{};
            const auto bind_it=catalog.bindings.find(game);
            const std::string bind=bind_it!=catalog.bindings.end()?bind_it->second:std::string{};
            auto trophies=Json::array();
            for(const auto& trophy:catalog.view["trophies"])if(field(trophy,"gameId",9)==game)
                trophies.push_back(Json{{"id",field(trophy,"id",32)}});
            auto title_it=catalog.game_titles.find(game);
            const std::string gtitle=title_it!=catalog.game_titles.end()?title_it->second:std::string{};
            page=Json::parse(web_linked_capture_page(roots,profile,game,linked_title,cursor,bind,trophies.dump(),gtitle),nullptr,false);
        }else{
            auto trophies=Json::array();
            for(const auto& trophy:catalog.view["trophies"])if(field(trophy,"gameId",9)==game)
                trophies.push_back(Json{{"id",field(trophy,"id",32)}});
            page=Json::parse(web_capture_page(roots,profile,game,cursor,catalog.bindings.at(game),trophies.dump()),nullptr,false);
        }
        if(!state.refresh(profile)||!state.available){reply(fd,"503 Service Unavailable");return;}
            if(!state.valid_cookie(req.header("cookie"))){reply(fd,"401 Unauthorized");return;}
        if(!unlinked&&state.current.hidden.contains(game)){reply(fd,"404 Not Found");return;}
        if(!page.is_object()){reply(fd,"503 Service Unavailable");return;}
        auto next=flag(page,"mediaMore")?field(page,"mediaCursor",64):std::string{};
        if(flag(page,"partial")&&(next.empty()||next==cursor)){reply(fd,"503 Service Unavailable");return;}
        Json items=Json::array();std::map<std::string,std::string> keys;
        for(const auto& capture:page["memories"])
            if(auto item=browser_capture(catalog,capture,keys,unlinked);!item.is_null())items.push_back(std::move(item));
        gallery.add(game,keys);
        reply(fd,"200 OK",Json{{"captures",std::move(items)},{"next",next}}.dump(-1,' ',false,Json::error_handler_t::replace),"application/json");
        return;
    }
    const auto image=[&](ArtRequest art){if(!images.start(client,req,roots,profile,std::move(art),state.current.pin,cache.revision))reply(fd,"503 Service Unavailable",{},"text/plain","Retry-After: 1\r\n");};
    if(path=="/api/cover"&&catalog.games.contains(id)){image({"cover",id});return;}
    if(path=="/api/background"&&catalog.games.contains(id)){image({"background",id});return;}
    constexpr std::string_view title_art="/api/title-art/";
    if(resource.starts_with(title_art)){
        auto rest=resource.substr(title_art.size());
        auto sep=rest.find('/');
        if(sep==9){
            auto tid=rest.substr(0,9),kind=rest.substr(10);
            if(real_game_id(tid)&&(kind=="cover"||kind=="background")&&!state.current.hidden.contains(tid)){
                image({kind,tid});return;
            }
        }
    }
    if(path=="/api/trophy"){
        for(const auto& trophy:catalog.view["trophies"]){
            if(field(trophy,"id",32)==id&&flag(trophy,"earned")&&flag(trophy,"stateKnown")){
                image({"trophy",id});return;
            }
        }
    }
    const std::string* key=nullptr;
    if(auto media=catalog.media.find(id);media!=catalog.media.end())key=&media->second;
    else if(auto media=gallery.entries.find(id);media!=gallery.entries.end()&&(media->second.first=="_unlinked"||catalog.games.contains(media->second.first)))key=&media->second.second;
    if(key){
        if(prepare&&path=="/api/download-ticket"){
            if(transfers.download_busy()){reply(fd,"503 Service Unavailable");return;}
            std::uint64_t size=0;FD media(open_web_capture(roots,profile,*key,size));
            if(media.n<0){reply(fd,"404 Not Found");return;}
            if(!state.refresh(profile)||!state.available){reply(fd,"503 Service Unavailable");return;}
            if(!state.valid_cookie(req.header("cookie"))){reply(fd,"401 Unauthorized");return;}
            const auto title=capture_owner_id(*key);
            if(state.current.hidden.contains(title)){reply(fd,"404 Not Found");return;}
            const auto token=state.authorize_download(id);
            if(token.empty()){reply(fd,"429 Too Many Requests");return;}
            reply(fd,"200 OK",Json{{"url",std::string(download_path)+id+"?ticket="+token}}.dump(),"application/json");
            return;
        }
        if(path=="/api/preview"){image({"mediaThumb",*key});return;}
        if(path=="/api/media"||path=="/api/download"||path=="/api/original"){
            if(!transfers.start(client,req,roots,profile,*key,id,path!="/api/media",state.current.pin))
                reply(fd,"503 Service Unavailable",{},"text/plain","Retry-After: 2\r\n");
            return;
        }
    }
    reply(fd,"404 Not Found");
}
enum class ServerVersion {absent,current,old};
ServerVersion existing_server(std::uint32_t address) {
    FD fd(socket(AF_INET,SOCK_STREAM,0));if(fd.n<0)return ServerVersion::absent;
    sockaddr_in addr{};addr.sin_family=AF_INET;addr.sin_port=htons(web_port);addr.sin_addr.s_addr=address;
    const auto flags=fcntl(fd.n,F_GETFL,0);
    if(flags<0||fcntl(fd.n,F_SETFL,flags|O_NONBLOCK)<0)return ServerVersion::absent;
    if(connect(fd.n,reinterpret_cast<sockaddr*>(&addr),sizeof addr)!=0){
        if(errno!=EINPROGRESS)return ServerVersion::absent;
        pollfd pending{fd.n,POLLOUT,0};int error=0;socklen_t size=sizeof error;
        if(poll(&pending,1,120)<=0||getsockopt(fd.n,SOL_SOCKET,SO_ERROR,&error,&size)!=0||error)return ServerVersion::absent;
    }
    constexpr char request[]="GET /internal/status HTTP/1.1\r\nHost: localhost\r\nConnection: close\r\n\r\n";
    auto until=Clock::now()+700ms;
    if(!transmit(fd.n,request,sizeof request-1,until))return ServerVersion::absent;
    std::string result;
    while(Clock::now()<until&&result.size()<2048){
        pollfd wait{fd.n,POLLIN,0};if(poll(&wait,1,100)<=0)continue;
        char bytes[512];auto n=recv(fd.n,bytes,sizeof bytes,MSG_DONTWAIT);
        if(n<=0)break;
        result.append(bytes,static_cast<std::size_t>(n));
        if(result.starts_with("HTTP/1.1 200 ")){
            if(result.ends_with(internal_status))return ServerVersion::current;
            if(result.ends_with("TROFY-WEB-BETA/1")||result.ends_with("TROFY-WEB-BETA/2")||
               result.ends_with("TROFY-WEB-BETA/3")||result.ends_with("TROFY-WEB-BETA/4")||result.ends_with("TROFY-WEB-BETA/5")||
               result.ends_with("TROFY-WEB-BETA/6")||result.ends_with("TROFY-WEB-BETA/7")||result.ends_with("TROFY-WEB-BETA/8")||
               result.ends_with("TROFY-WEB-BETA/9")||result.ends_with("TROFY-WEB-BETA/10")||result.ends_with("TROFY-WEB-BETA/11")||
               result.ends_with("TROFY-WEB-BETA/12")||result.ends_with("TROFY-WEB-BETA/13")||result.ends_with("TROFY-WEB-BETA/14")||
               result.ends_with("TROFY-WEB-BETA/15")||result.ends_with("TROFY-WEB-BETA/16")||
               result.ends_with("TROFY-WEB-BETA/17")||result.ends_with("TROFY-WEB-BETA/18"))return ServerVersion::old;
        }
    }
    return ServerVersion::absent;
}
bool request_stop_existing_server(std::uint32_t address) {
    FD fd(socket(AF_INET,SOCK_STREAM,0));if(fd.n<0)return false;
    sockaddr_in addr{};addr.sin_family=AF_INET;addr.sin_port=htons(web_port);addr.sin_addr.s_addr=address;
    const auto flags=fcntl(fd.n,F_GETFL,0);
    if(flags<0||fcntl(fd.n,F_SETFL,flags|O_NONBLOCK)<0)return false;
    if(connect(fd.n,reinterpret_cast<sockaddr*>(&addr),sizeof addr)!=0){
        if(errno!=EINPROGRESS)return false;
        pollfd pending{fd.n,POLLOUT,0};int error=0;socklen_t size=sizeof error;
        if(poll(&pending,1,150)<=0||getsockopt(fd.n,SOL_SOCKET,SO_ERROR,&error,&size)!=0||error)return false;
    }
    constexpr char request[]="POST /internal/stop HTTP/1.1\r\nHost: localhost\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
    auto until=Clock::now()+500ms;
    if(!transmit(fd.n,request,sizeof request-1,until))return false;
    std::string result;
    while(Clock::now()<until&&result.size()<256){
        pollfd wait{fd.n,POLLIN,0};if(poll(&wait,1,100)<=0)continue;
        char bytes[128];auto n=recv(fd.n,bytes,sizeof bytes,MSG_DONTWAIT);
        if(n<=0)break;
        result.append(bytes,static_cast<std::size_t>(n));
        if(result.starts_with("HTTP/1.1 200 "))return true;
    }
    return false;
}
}

void serve_web(unsigned profile,const Roots& roots,const std::function<bool(const std::string&)>& ack,int control) {
    if(config(profile).availability==Availability::unavailable)(void)initialize_store(profile);
    FD lease(web_profile_lease(profile));
    if(lease.n<0){
        if(config(profile).pin.empty()){ack("WEB:STANDBY");return;}
        auto lan=local_address();
        if(lan.ip.empty()){ack("WEB:NO_LAN");return;}
        bool replaced=false;
        for(unsigned attempt=0;attempt<3&&active_profile(profile);attempt++){
            auto version=existing_server(lan.address);
            if(version==ServerVersion::current){ack("http://"+lan.ip+":"+std::to_string(web_port));return;}
            if(version==ServerVersion::old){
                if(request_stop_existing_server(lan.address)){
                    for(unsigned wait=0;wait<15&&active_profile(profile);wait++){
                        poll(nullptr,0,120);
                        int next_fd=web_profile_lease(profile);
                        if(next_fd>=0){lease.n=next_fd;replaced=true;break;}
                    }
                    if(replaced)break;
                }
                ack("WEB:RESTART_REQUIRED");return;
            }
            poll(nullptr,0,120);
        }
        if(!replaced){ack("WEB:NOT_READY");return;}
    }
    auto wait_event=[&](int listener,int timeout){
        pollfd fds[]={{listener,POLLIN,0},{control,POLLIN,0}};
        if(poll(fds,2,timeout)<=0)return 0;
        if(fds[1].revents&&(!(fds[1].revents&POLLIN)||!local_range(control,roots,profile)))return -1;
        return (fds[0].revents&POLLIN)?1:0;
    };
    bool acknowledged=false;
    const auto report=[&](const std::string& message){
        if(acknowledged)return true;
        if(!ack(message))return false;
        acknowledged=true;alarm(0);return true;
    };
    SessionState state;
    GalleryMedia gallery;
    CatalogCache cache;
    bool stop_requested=false;
    while(!stop_requested&&profile_availability(profile)!=Availability::other_profile){
        if(!state.refresh(profile)){
            if(!report("WEB:STANDBY"))return;
            if(wait_event(-1,500)<0)return;
            continue;
        }
        const auto lan=local_address();
        if(lan.ip.empty()){
            if(!report("WEB:NO_LAN"))return;
            if(wait_event(-1,1200)<0)return;
            continue;
        }
        const auto authority=lan.ip+":"+std::to_string(web_port);
        FD listener(socket(AF_INET,SOCK_STREAM,0));
        int yes=1;if(listener.n>=0)setsockopt(listener.n,SOL_SOCKET,SO_REUSEADDR,&yes,sizeof yes);
        sockaddr_in bound{};bound.sin_family=AF_INET;bound.sin_port=htons(web_port);bound.sin_addr.s_addr=lan.address;
        if(listener.n<0||bind(listener.n,reinterpret_cast<sockaddr*>(&bound),sizeof bound)!=0||listen(listener.n,32)!=0){
            if(!report("WEB:PORT_UNAVAILABLE"))return;
            if(wait_event(-1,1200)<0)return;
            continue;
        }
        if(!report("http://"+authority))return;
        TransferPool transfers;
        ImagePool images;
        auto next_lan_check=Clock::now()+1200ms;
        while(!stop_requested&&state.refresh(profile)){
            if(Clock::now()>=next_lan_check){
                const auto current_lan=local_address();
                if(current_lan.address!=lan.address||current_lan.mask!=lan.mask)break;
                next_lan_check=Clock::now()+1200ms;
            }
            int event=wait_event(listener.n,400);
            if(event<0)return;
            if(!event)continue;
            sockaddr_in peer{};socklen_t length=sizeof peer;
            FD client(accept(listener.n,reinterpret_cast<sockaddr*>(&peer),&length));
            if(client.n>=0)handle(client,peer,lan,authority,profile,roots,state,transfers,gallery,cache,images,stop_requested);
            if(avatar_event){
                if(control>=0&&!transmit(control,&avatar_event,1,Clock::now()+100ms))return;
                avatar_event=0;
            }
        }
        close(std::exchange(listener.n,-1));
    }
}
}
