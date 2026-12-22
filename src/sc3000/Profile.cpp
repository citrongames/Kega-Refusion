#include "Profile.h"
#include <zlib.h>

unsigned scCartridgeProfile(const QString& extension, QByteArrayView data) {
    if (extension!="sg" && extension!="sc" && extension!="bin") return 0;
    if (data.size()>512 && data.size()%8192==512) data=data.sliced(512);
    if (!data.empty() && data.size()<=49152) {
        const auto *p=reinterpret_cast<const uint8_t*>(data.data());
        const auto id=kr_sc_identify(p, unsigned(data.size()), crc32(0,p,unsigned(data.size())));
        if (id) return id;
    }
    return extension=="sc" ? KR_SC_LINEAR : KR_SC_OFF;
}
