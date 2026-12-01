#pragma once
#include <QByteArrayView>
#include <QCryptographicHash>
#include "accessory_port.h"
namespace PicoCartridge {
struct Profile { const char* name; unsigned copera=0,accessory=0,keyboard=0,mouse=0,voice=0; };
struct Entry { qsizetype size; const char* sha; Profile profile; };
inline constexpr Entry profiles[]={
  // Verified Pico I/O routines despite IAC/GENESIS console text; exact payloads only.
  {524288,"1e3e025a78894a06d839bd127c3e37dc6dccf53b03dc63309e1ee570fa15eb04",{"Soreike! Anpanman no Game de Asobou Anpanman (Japan)"}},
  {524288,"c47213e344b85587556d1d45ad9886db6d938061eb4f5d3d1d0c565f41b1fa20",{"Tails and the Music Maker (USA) (Beta) (1994-06-01)"}},
  {524288,"26d3c22671e75b1474e7ddaf17b4a9e1f23fd4b45fe1799c1a069c471aa15980",{"Tails and the Music Maker (USA) (Beta) (1994-06-08)"}},
  {1048576,"9326fd371ff0853a97b8c18b5dc585b2e9e486a71f47f6a119eb439a75887977",{"Yukai na Mori no Packet",0,0,0,0,1}},
  {2097152,"ba9f474b2f898a8546bc25c4534eff8a56cfafe5984067fe7cce8b423ac55aa2",{"Anpanman no Hajimete Mouse Pico - Anpanman to PC Renshuu! (Japan)",0,0,0,1}},
  {2097152,"092b6d3ed50597192d46c4e2b6e09b8b1603ac49903793afdf26f673a6d4f0d6",{"Pet to Issho ni Tanoshiku Asobo - Pasokon Pico (Japan)",0,0,1,2}},
  {1048576,"8034523c09dd55b92f42fdffb27f3ef38e1574fb95b61e24ef0a08e2fa20f626",{"Keyboard Pico - Kantan Waku Waku Keyboard (Japan)",0,0,1}},
  {1048576,"81fd99ca137a8a6397c9797f1739d89c3d7ee1bf459cfd8a401a8369563329bd",{"Kibodeu Piko (Korea)",0,0,1}},
  {1048576,"91342c77b83d6ac7411d9b23b98db2c2633cb58581db889d4b00f7c0b47cb4d0",{"Keyboard Pico 2 - Sawattemiyou! Yoiko no Hajimete Keyboard (Japan)",0,0,1}},
  {2097152,"a050f9721ed3a4b9eb79e124718cdde5689cedd70d437d7cba2b30747db2182b",{"Kitty to Minna no Keyboard Pico - Kitty to Minna no Hajimete no Keyboard! (Japan)",0,0,1}},
  {2097152,"d5779b572002e6e3785b42932d064270379b54975202934258684f663e775fe2",{"Cooking Pico (Korea)",0,SPE_ACCESSORY_DIRECT8}},
  {2097152,"b1e9efbf94021543681c391020db9a694971135c0e7d33499879523492e5331f",{"Cooking Pico - Minna to Issho ni Hajimete Cooking!",0,SPE_ACCESSORY_DIRECT8}},
  {2097152,"5683bd49461d3e1200ac2a6c79e6ab6b2255475b30182d9e1b3911937aa03640",{"Dance Pico - Hashitte Odotte Chou Happy!",0,SPE_ACCESSORY_DANCE_SERIAL9}},
  {2097152,"9506c2effcf37c9a492a7fe9087a8e9b4381b24bc051117913ccf2e54e3edb07",{"Drive Pico - Go Go! Car Navi Touring!",0,SPE_ACCESSORY_DRIVE8}},
  {2097152,"c4768d64dcdfdadce7a9bf69628ade9c6544d215d45fa748a7e4fbe62577baae",{"Fishing Pico - Donald no Adventure Fishing",0,SPE_ACCESSORY_DIRECT8}},
  {1048576,"9c6b9b18bb302e0094cf947c74cc7d3e3c604682fd997aeea39e351b87242fcd",{"Gabutcho Tsuri Gakkou - Yatta ne! Boku wa Tsuri Meijn",0,SPE_ACCESSORY_DIRECT8}},
  {2097152,"2e3725d59647e7a6793de786ff10d091e1a42c431dd88ad233913fd33f296be1",{"Oryouri Daisuki! Kitchen Pico",0,SPE_ACCESSORY_DIRECT8}},
  {2097152,"e793c82b790bdace6062b3e05d8253c0b9fa130829bef4b7d04891f03a85259b",{"Plarail Pico - Plarail de Asobou!",0,SPE_ACCESSORY_DIRECT8}},
  {2097152,"6af6695f1165a1b0552632818b75991ea48010ddc7deee0937617338586dca1e",{"Yasashiku Oteate Pico Clinic! - Kangofu-san Pico",0,SPE_ACCESSORY_CLINIC5}},
  {1048576,"682715376ff88a4d826368db980662b5e3e80dcfb70348bcd0babf6611f9e99d",{"Copera no Chikyuu Daisuki",1,0}},
  {1048576,"f02326ce3b659e404cce2f5afc6edd3a7ac3cf81eca94f2b557c660620c5748b",{"Copera no Kono Oto Naani",1,0}},
  {1048576,"42c78295fc1683cfe731bfe6c27bee844f8b955c8dd9b0cb80eec6ffc5918a82",{"Copera no Time Machine",1,0}},
  {1048576,"d1ba1fffd5086bceeb0580b94560d96ce0abf3ee1039ad117d0e3f2f59514161",{"Do Re Mi Fa Densetsu",1,0}},
  {1048576,"635d559224527124c7977c90b7a6f185c4270d8dace00e68b8b2bfad1449e476",{"Melody Land",1,0}},
  {1048576,"1b6cc69e32117e37c306d9034324df7251d7dec5c9ae348300e279316917bb61",{"Mike to Asobou Tobidase Milky Way",1,0}},
  {1048576,"e81107af0c37ce517d1d976e4b32ded443d08cbcd0ebec34d2baeb7e409b6397",{"Otto Katachitchi",1,0}},
  {1048576,"da80498e127d82c18cab2ce41d3f3766a668979bd598700d02488c3f45a1c928",{"Outa no Canvas",1,0}},
  {1048576,"971d44a418043b011cdd768d024201ae9548a8bd9656ba68aeaa0d5ac830c070",{"Anpanman Pico - Waku Waku Pan Koujou",0,SPE_ACCESSORY_BANK16_HIGH_FIRST}},
  {1048576,"e490cedc01fc431c85f9c5ab4d4329f97c8b37533e654f665f08d90989341fb2",{"Doubutsu Pico - Hamster Land",0,SPE_ACCESSORY_BANK16_LOW_FIRST}},
  {1048576,"ef5d21bdc135b1008cea413364c0a3ba2d0d01f35d4a9fcdd27a47b2fac8d3aa",{"Shin Ultraman Pico - Ultra Fighting Base",0,SPE_ACCESSORY_BANK16_LOW_FIRST}},
  {2097152,"347e427d6c30468c54c17e8c7b6e15a5371219c6f55c506d81a59d7ea264fc86",{"Oshare Pico - Suteki ni Henshin! Runa-chan no Oshare Hair Salon",0,SPE_ACCESSORY_HAIR16}},
  {2097152,"8d95e7d22bad378b9da88df6afeb43771fd391c00fadd773376486f477a6708f",{"Pocket Monsters Advance Generation - Minna de Pico - Pokemon Wai Wai Battle!",0,SPE_ACCESSORY_DIRECT8}},
  {2097152,"604916746909ecb27216772e2f0f0258f74c94c957fb020270f2bb29864a4196",{"Issho ni Pico - Itsudemo Issho Doraemon",0,SPE_ACCESSORY_DORA_SERIAL5}},
  {2097152,"395b2aecfa5bf45a1b2c66f52b9427dd77bf9c013fd076fd7db41169e2dbe94c",{"Tomica Pico - Bokura no Machi Tomica Town de Asobou!",0,SPE_ACCESSORY_TOMICA_SERIAL10}},
  {2097152,"ff59ead1aa84acaf87e147a28a525d0b73eb21e8b0e44f70afd0694c766b47d2",{"Tomica Pico Rescue Parking - Kinkyuu Shutsudou! Hataraku Norimono",0,SPE_ACCESSORY_RESCUE_SERIAL14}},
  {1048576,"0767aca06da6d1149668526ec34f732b2361d904d3de4c331a5c53257115593b",{"Moshi Moshi Pico - Dare ga Deru kana Moshi Moshi Pico de TV to Oshaberi!",0,SPE_ACCESSORY_PHONE_KEYPAD13}},
  {2097152,"1192065ea546aebff0ffba3a3d8896cd027b3f7042a64042f711d9ff60ded0a3",{"Soreike! Anpanman - Anpanman to Denwa de Asobou!",0,SPE_ACCESSORY_PHONE_KEYPAD13}},
  {2097152,"31c8e103899ba2f63ec3bfeaf45fd9353fd782f8ca2347d560a789df1768ca8d",{"Rhythm Pico - Pippi-chan to Rhythm Asobi",0,SPE_ACCESSORY_RHYTHM24}},
};
inline const Profile* identify(QByteArrayView rom) {
    if(rom.size()<512)return nullptr;
    bool possible=false;
    for(const auto& p:profiles)if(p.size==rom.size()){possible=true;break;}
    if(!possible)return nullptr;
    const auto hash=QCryptographicHash::hash(rom.sliced(512),QCryptographicHash::Sha256).toHex();
    for(const auto& p:profiles)if(p.size==rom.size() && hash==p.sha)return &p.profile;
    return nullptr;
}
inline bool header(QByteArrayView rom) {
    if(rom.size()<512)return false;
    const auto h=rom.sliced(256,16);
    return h.startsWith("SEGA PICO") || h.startsWith("IMA IKUNOUJYUKU ") || h.startsWith("IMA IKUNOJYUKU  ");
}
inline unsigned configuration(const Profile* p) {
    return 0x80000000u | (p ? p->accessory | (p->keyboard<<8) | (p->mouse<<9) | (p->voice<<11) : 0);
}
}
