// GPL-3.0-or-later. No general image/file loading API is exposed to JavaScript.
#include "startup_artwork.hpp"
#include "artwork.hpp"
extern "C" {
#include "er_scene.h"
}
#include <string>
#include <vector>
namespace {
struct Asset {std::string name;std::vector<std::uint16_t> pixels;};
std::vector<Asset> assets;
bool title_id(const std::string& id){
    if(id.size()!=9||(id.compare(0,4,"PPSA")&&id.compare(0,4,"CUSA")&&id.compare(0,4,"CUST")))return false;
    return id.find_first_not_of("0123456789",4)==std::string::npos;
}
}
void trofy_register_startup_artwork(JSContext* ctx,JSValueConst snapshot){
    if(!assets.empty())return; // One publication per launch; no unbounded cache.
    std::size_t used=0;
    auto load=[&](const char* collection,const char* property,unsigned default_side,unsigned limit){
      auto games=JS_GetPropertyStr(ctx,snapshot,collection);
      auto length=JS_GetPropertyStr(ctx,games,"length");unsigned count=0;
      JS_ToUint32(ctx,&count,length);JS_FreeValue(ctx,length);
      for(unsigned i=0;i<count&&i<limit;i++){
        auto game=JS_GetPropertyUint32(ctx,games,i);
        auto art=JS_GetPropertyStr(ctx,game,"localArtwork");
        unsigned side=default_side;
        if(default_side==trofy::thumbnail_side){
            auto size=JS_GetPropertyStr(ctx,game,"localArtworkSide");
            unsigned candidate=0;JS_ToUint32(ctx,&candidate,size);JS_FreeValue(ctx,size);
            // Only the first game can register a 512px hero image.
            if(candidate==trofy::hero_thumbnail_side&&i==0)side=candidate;
        }
        auto required=trofy::thumbnail_text_size(side);
        if(JS_IsString(art)&&used+required<=trofy::artwork_wire_budget){
            auto id_value=JS_GetPropertyStr(ctx,game,"id");
            std::size_t id_size=0,encoded_size=0;
            const char* id=JS_ToCStringLen(ctx,&id_size,id_value);
            const char* encoded=JS_ToCStringLen(ctx,&encoded_size,art);
            Asset asset;
            std::string key=id?std::string(id,id_size):std::string{};
            bool valid=id_size==9&&title_id(key);
            if(default_side==trofy::trophy_thumbnail_side)valid=id_size==14&&title_id(key.substr(0,9))&&key[9]=='-'
                &&key.find_first_not_of("0123456789",10)==std::string::npos;
            if(id&&encoded&&valid&&encoded_size==required
               &&trofy::unpack_thumbnail(std::string(encoded,encoded_size),asset.pixels,side)){
                asset.name=std::string("trofy-local-")+property+"-"+key;
                er_image_load_rgb565(asset.name.c_str(),asset.pixels.data(),side,side);
                JS_SetPropertyStr(ctx,game,property,JS_NewString(ctx,asset.name.c_str()));
                assets.push_back(std::move(asset));used+=encoded_size;
            }
            JS_FreeCString(ctx,id);JS_FreeCString(ctx,encoded);JS_FreeValue(ctx,id_value);
        }
        // Do not retain the larger transport encoding in the JS heap.
        auto key=JS_NewAtom(ctx,"localArtwork");JS_DeleteProperty(ctx,game,key,0);JS_FreeAtom(ctx,key);
        key=JS_NewAtom(ctx,"localArtworkSide");JS_DeleteProperty(ctx,game,key,0);JS_FreeAtom(ctx,key);
        JS_FreeValue(ctx,art);JS_FreeValue(ctx,game);
      }
      JS_FreeValue(ctx,games);
    };
    load("games","cover",trofy::thumbnail_side,128);
    load("trophies","icon",trofy::trophy_thumbnail_side,4096);
}
void trofy_release_startup_artwork(){
    for(auto& asset:assets)er_image_unload(asset.name.c_str());assets.clear();
}
