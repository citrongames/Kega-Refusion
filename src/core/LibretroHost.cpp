#include "pico/Cartridge.h"
#include "sc3000/Profile.h"
#include "sc3000/Keys.h"
#include "i18n/Localization.h"
#include "LibretroHost.h"
#include "LibretroHostApi.h"
#include "DataFolders.h"
#include "StateCompression.h"
#include <QSysInfo>
#ifdef Q_OS_ANDROID
#include <cstdio>
extern "C" FILE *kega_android_open_media(const char *);
#endif
#include <rc_hash.h>
#include <rc_consoles.h>
#include "RomArchive.h"
#include "RomPatchSet.h"
#include "CartridgeLimits.h"
#include "CartridgeProfile.h"
#include "VideoFrameGeometry.h"
#include "SegaCdBios.h"
#include "SegaLdBios.h"
#include "megald/media/media.h"
#include "Sega32xBios.h"
#include "MegaDriveBios.h"
#include "CoreFileSystem.h"
#include "StateFile.h"
#include "ScriptStateEnvelope.h"
#include <QCryptographicHash>
#include <QByteArrayView>
#include <QDir>
#include <QSet>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonValue>
#include <QtEndian>
#include <cstring>
#include <cmath>
#include <limits>
#include <atomic>
#include <algorithm>
#include <chrono>

thread_local LibretroHost* LibretroHost::active_ = nullptr;

namespace {
std::atomic<LibretroHost*> coreOwner{nullptr};
constexpr char bootRomKey[] = "genesis_plus_gx_bios";
constexpr const char* biosRoleNames[]{"bios_CD_J.bin", "bios_CD_U.bin", "bios_CD_E.bin",
    "32X_G_BIOS.BIN", "32X_M_BIOS.BIN", "32X_S_BIOS.BIN", "bios_LD_J.bin", "bios_LD_U.bin"};
QString resolvedBiosPath(const QString& biosDirectory, const QString& role, const std::array<QString,3>& selected = {}) {
    QString error;
    for (int i=0; i<3; ++i)
        if (role == QLatin1String(biosRoleNames[i])) return SegaCdBios::resolveInDirectory(biosDirectory,i+1,error,selected[i]);
    constexpr Sega32xBios::Piece pieces[]{Sega32xBios::Piece::M68k,
        Sega32xBios::Piece::MasterSh2,Sega32xBios::Piece::SlaveSh2};
    for (int i=0; i<3; ++i)
        if (role == QLatin1String(biosRoleNames[i+3])) return Sega32xBios::resolveInDirectory(biosDirectory,pieces[i],error);
    for (int i=0; i<2; ++i)
        if (role == QLatin1String(biosRoleNames[i+6])) return SegaLdBios::resolveInDirectory(biosDirectory,i+1,error);
    return {};
}
// The fallback is part of 32X execution. Bump a role's version if its
// built-in boot program or deterministic boot behavior changes.
QString biosFingerprint(const QString& biosDirectory, const QString& role, bool cartridge, const std::array<QString,3>& selected = {}) {
    if (role == QLatin1String(MegaDriveBios::fileName))
        return MegaDriveBios::find(biosDirectory).bytes.isEmpty() ? QString() : QString::fromLatin1(MegaDriveBios::sha256);
    int index = 0;
    while (index < 8 && role != QLatin1String(biosRoleNames[index])) ++index;
    if (index == 8) return {};
    static constexpr qint64 sizes[]{131072,131072,131072,256,2048,1024,131072,131072};
    static const QString fallback[]{QStringLiteral("missing"),QStringLiteral("missing"),
        QStringLiteral("missing"),QStringLiteral("builtin-32x-g-v1"),
        QStringLiteral("builtin-32x-m-v1"),QStringLiteral("builtin-32x-s-v1"),
        QStringLiteral("missing"),QStringLiteral("missing")};
    QFile file(resolvedBiosPath(biosDirectory,role,selected));
    if (file.fileName().isEmpty() || !file.open(QIODevice::ReadOnly))
        return index == 4 && cartridge ? QStringLiteral("builtin-32x-m-v2") : fallback[index];
    if (file.size() != sizes[index]) return QStringLiteral("invalid");
    QCryptographicHash hash(QCryptographicHash::Sha256);
    return hash.addData(&file) ? QString::fromLatin1(hash.result().toHex())
                               : QStringLiteral("unreadable");
}
constexpr qsizetype maxStateSize = 64 * 1024 * 1024;
constexpr qsizetype maxAchievementProgressSize = 2 * 1024 * 1024;
// The largest supported RetroAchievements map is Sega CD: 0xB0000 bytes.
constexpr uint32_t maxAchievementSnapshotBytes = 1024 * 1024;
constexpr qsizetype achievementSnapshotHeaderSize = 16;
constexpr qsizetype achievementSnapshotRegionSize = 8;
constexpr uint32_t nullAchievementSnapshotOffset = 0xffffffffu;
constexpr char achievementSnapshotMagic[] = "KRACHS01";
bool mdControllerHardware(unsigned system) { return system == 0x80 || system == 0x84; }
bool smsControllerHardware(unsigned system) {
    return system == 0x10 || system == 0x20 || system == 0x21 || system == 0x81;
}
const QByteArray achievementStateMagic("KRHOST01", 8);
constexpr qsizetype stateHeaderSize = 108;
constexpr auto dmcPcmKey = "kegarefusion_firecore_dmc_pcm";
constexpr char cd32xRamCartKey[] = "kegarefusion_cd32x_ram_cart";
const char* cd32xRamCartOption(Cd32xRamCart cart) {
    switch (cart) {
    case Cd32xRamCart::MiB4: return "4";
    case Cd32xRamCart::MiB8: return "8";
    case Cd32xRamCart::MiB16: return "16";
    default: return "disabled";
    }
}
constexpr char ym2612Key[] = "genesis_plus_gx_ym2612";
constexpr char audioFilterKey[] = "genesis_plus_gx_audio_filter";
constexpr char screenBordersKey[] = "genesis_plus_gx_overscan";
const char* ym2612Model(bool nuked) { return nuked ? "nuked (ym2612)" : "mame (ym2612)"; }
constexpr qsizetype runClockBytes = 24;
constexpr char runClockMagic[] = "KRTIMER1";
const QByteArray stateMagic("KRSTATE1", 8);
bool validGeometry(const retro_game_geometry& geometry) {
    return geometry.base_width && geometry.base_height && geometry.base_width <= 4096 &&
        geometry.base_height <= 4096 && std::isfinite(geometry.aspect_ratio) &&
        geometry.aspect_ratio >= 0 && geometry.aspect_ratio <= 10;
}
bool validAvInfo(const retro_system_av_info& av) {
    return validGeometry(av.geometry) && std::isfinite(av.timing.fps) &&
        av.timing.fps >= 1 && av.timing.fps <= 240 && std::isfinite(av.timing.sample_rate) &&
        av.timing.sample_rate >= 8000 && av.timing.sample_rate <= 192000;
}
QByteArray digest(const QByteArray& data) { return QCryptographicHash::hash(data, QCryptographicHash::Sha256); }
QString readableSaveStem(QString fileName) {
    fileName.replace(QLatin1Char('\\'), QLatin1Char('/'));
    const QString stem = QFileInfo(fileName).completeBaseName().left(256);
    QString name; name.reserve(180);
    int bytes = 0;
    for (uint cp : stem.toUcs4()) {
        if (cp < 32 || cp == 127 || cp == '<' || cp == '>' || cp == ':' || cp == '"' ||
            cp == '/' || cp == '\\' || cp == '|' || cp == '?' || cp == '*') cp = '_';
        const int length = cp < 0x80 ? 1 : cp < 0x800 ? 2 : cp < 0x10000 ? 3 : 4;
        if (bytes + length > 180) break;
        bytes += length;
        if (cp <= 0xffff) name.append(QChar(ushort(cp)));
        else { name.append(QChar(QChar::highSurrogate(cp))); name.append(QChar(QChar::lowSurrogate(cp))); }
    }
    name = name.trimmed();
    while (!name.isEmpty() && (name.back() == QLatin1Char('.') || name.back().isSpace())) name.chop(1);
    if (name.isEmpty()) name = QStringLiteral("game");
    const QString device = name.section(QLatin1Char('.'), 0, 0).toUpper();
    const bool numbered = device.size() == 4 &&
        (device.startsWith(QLatin1String("COM")) || device.startsWith(QLatin1String("LPT"))) &&
        ((device[3] >= QLatin1Char('1') && device[3] <= QLatin1Char('9')) ||
         device[3].unicode() == 0xb9 || device[3].unicode() == 0xb2 || device[3].unicode() == 0xb3);
    if (numbered || device == QLatin1String("CON") || device == QLatin1String("PRN") ||
        device == QLatin1String("AUX") || device == QLatin1String("NUL") ||
        device == QLatin1String("CONIN$") || device == QLatin1String("CONOUT$") || device == QLatin1String("CLOCK$"))
        name.prepend(QLatin1Char('_'));
    return name;
}

}
LibretroHost::LibretroHost(QString corePath, QString dataPath)
    : library_(corePath), api_(std::make_unique<Api>()), dataPath_(QDir(dataPath).absolutePath()) {
    av_.timing.fps = 60.0;
    av_.timing.sample_rate = 48000.0;
}
LibretroHost::~LibretroHost() {
    unload();
    Activation scope(this);
    if (scope.previous==this) scope.previous=nullptr;
    if (initialized_) api_->deinit();
    if (active_ == this) active_ = nullptr;
    LibretroHost* expected = this;
    coreOwner.compare_exchange_strong(expected, nullptr);
    library_.unload();
}
std::uint64_t LibretroHost::papriumMusicRead(void* user, unsigned track,
                                             std::uint64_t frame, std::int16_t* interleaved,
                                             std::size_t frames) {
    if (!user) return 0;
    auto& music = *static_cast<PapriumMusic*>(user);
    if (!frames) {
        if (frame == 0) return music.frames(track);
        if (frame == 1) return std::uint64_t(music.sampleRate(track));
        return 0;
    }
    return music.read(track, frame, interleaved, frames);
}
QString LibretroHost::dataFolder(const QString& category) const {
    const auto found = dataFolders_.constFind(category);
    return found == dataFolders_.cend() ? DataFolders::path(dataPath_,category) : found.value();
}
bool LibretroHost::selectDataFolders(QString& error) {
    const auto folders = linkParent_ ? linkParent_->dataFolders_ : DataFolders::paths(dataPath_);
    for (const auto& name : {"bios", "saves", "states"}) {
        const QString directory = folders.value(QString::fromLatin1(name));
        if (directory.isEmpty() || !QDir().mkpath(directory)) {
            error = Localization::text(QStringLiteral("Нет доступа для записи в каталог данных: %1")).arg(directory);
            return false;
        }
    }
    dataFolders_ = folders;
    for(int i=0;i<3;++i)cdBiosSelection_[i]=linkParent_?linkParent_->cdBiosSelection_[i]:SegaCdBios::selection(dataPath_,i+1);
    // The native core requests these pointers at each load. Keep their backing
    // storage unchanged until the previous content has finished unloading.
    systemPath_ = QDir::toNativeSeparators(dataFolder(QStringLiteral("bios"))).toUtf8();
    savePath_ = QDir::toNativeSeparators(dataFolder(QStringLiteral("saves"))).toUtf8();
    return true;
}
bool LibretroHost::initialize(QString& error) {
    if (initialized_) return true;
    if (active_ && active_ != this && active_ != linkParent_) {
        error = Localization::text(QStringLiteral("В одном потоке может работать только одно ядро.")); return false;
    }
    if (!selectDataFolders(error)) return false;
    QFile binary(library_.fileName());
    if (!binary.open(QIODevice::ReadOnly)) {
        error = Localization::text(QStringLiteral("Не найдено ядро: %1")).arg(library_.fileName()); return false;
    }
    QCryptographicHash coreHash(QCryptographicHash::Sha256);
    if (!coreHash.addData(&binary)) { error = Localization::text(QStringLiteral("Не удалось прочитать ядро.")); return false; }
    coreHash_ = coreHash.result();
    exactCoreHash_ = coreHash_;
    if (linkParent_) library_.setLoadHints(QLibrary::ResolveAllSymbolsHint | QLibrary::DeepBindHint);
    if (!library_.load()) { error = library_.errorString(); return false; }
#ifdef Q_OS_ANDROID
    using SetMediaOpener = void (*)(FILE *(*)(const char *));
    auto setMediaOpener = reinterpret_cast<SetMediaOpener>(library_.resolve("retro_kegarefusion_android_media_open"));
    if (!setMediaOpener) { error = library_.errorString(); return false; }
    setMediaOpener(kega_android_open_media);
#endif
#define RESOLVE(name) api_->name = reinterpret_cast<decltype(api_->name)>(library_.resolve("retro_" #name)); \
    if (!api_->name) { error = Localization::text(QStringLiteral("Ядро не поддерживает retro_%1")).arg(QStringLiteral(#name)); return false; }
    RESOLVE(init); RESOLVE(deinit); RESOLVE(api_version); RESOLVE(get_system_info); RESOLVE(get_system_av_info);
    RESOLVE(set_environment); RESOLVE(set_video_refresh); RESOLVE(set_audio_sample); RESOLVE(set_audio_sample_batch);
    RESOLVE(set_input_poll); RESOLVE(set_input_state); RESOLVE(set_controller_port_device);
    RESOLVE(load_game); RESOLVE(unload_game); RESOLVE(run); RESOLVE(reset); RESOLVE(serialize_size); RESOLVE(serialize);
    RESOLVE(unserialize); RESOLVE(get_memory_data); RESOLVE(get_memory_size);
#undef RESOLVE
    api_->link_io = reinterpret_cast<decltype(api_->link_io)>(library_.resolve("retro_kegarefusion_link_io"));
    api_->link_connect = reinterpret_cast<decltype(api_->link_connect)>(library_.resolve("retro_kegarefusion_link_connect"));
    api_->link_deadline = reinterpret_cast<decltype(api_->link_deadline)>(library_.resolve("retro_kegarefusion_link_deadline"));
    api_->link_latch = reinterpret_cast<decltype(api_->link_latch)>(library_.resolve("retro_kegarefusion_link_latch"));
    api_->link_restore_latch = reinterpret_cast<decltype(api_->link_restore_latch)>(library_.resolve("retro_kegarefusion_link_restore_latch"));
    api_->gg_link_state_size = reinterpret_cast<decltype(api_->gg_link_state_size)>(library_.resolve("retro_kegarefusion_gg_link_state_size"));
    api_->gg_link_state_save = reinterpret_cast<decltype(api_->gg_link_state_save)>(library_.resolve("retro_kegarefusion_gg_link_state_save"));
    api_->gg_link_state_load = reinterpret_cast<decltype(api_->gg_link_state_load)>(library_.resolve("retro_kegarefusion_gg_link_state_load"));
    api_->link_audio_size = reinterpret_cast<decltype(api_->link_audio_size)>(library_.resolve("retro_kegarefusion_link_audio_size"));
    api_->link_audio_save = reinterpret_cast<decltype(api_->link_audio_save)>(library_.resolve("retro_kegarefusion_link_audio_save"));
    api_->link_audio_load = reinterpret_cast<decltype(api_->link_audio_load)>(library_.resolve("retro_kegarefusion_link_audio_load"));
    api_->features = reinterpret_cast<decltype(api_->features)>(library_.resolve("retro_kegarefusion_core_features"));
    api_->input_polled = reinterpret_cast<decltype(api_->input_polled)>(library_.resolve("retro_kegarefusion_input_polled"));
    api_->rewind_video = reinterpret_cast<decltype(api_->rewind_video)>(library_.resolve("retro_kegarefusion_rewind_video"));
    api_->set_firecore_dmc_pcm = reinterpret_cast<decltype(api_->set_firecore_dmc_pcm)>(library_.resolve("retro_kegarefusion_set_firecore_dmc_pcm"));
    api_->ym2612_backend = reinterpret_cast<decltype(api_->ym2612_backend)>(library_.resolve("retro_kegarefusion_ym2612_backend"));
    api_->pico_page = reinterpret_cast<decltype(api_->pico_page)>(library_.resolve("retro_kegarefusion_pico_page"));
    api_->pico_profile = reinterpret_cast<decltype(api_->pico_profile)>(library_.resolve("retro_kegarefusion_pico_profile"));
    api_->sc_input = reinterpret_cast<decltype(api_->sc_input)>(library_.resolve("retro_kegarefusion_sc_input"));
    api_->pico_input = reinterpret_cast<decltype(api_->pico_input)>(library_.resolve("retro_kegarefusion_pico_input"));
    api_->system_hw = reinterpret_cast<decltype(api_->system_hw)>(library_.resolve("retro_kegarefusion_system_hw"));
    api_->debug_locations = reinterpret_cast<decltype(api_->debug_locations)>(library_.resolve("retro_kegarefusion_debug_locations_v1"));
    api_->coverage_sources = reinterpret_cast<decltype(api_->coverage_sources)>(library_.resolve("retro_kegarefusion_coverage_sources_v1"));
    api_->coverage_bind = reinterpret_cast<decltype(api_->coverage_bind)>(library_.resolve("retro_kegarefusion_coverage_bind_v1"));
    api_->trace_bind = reinterpret_cast<decltype(api_->trace_bind)>(library_.resolve("retro_kegarefusion_trace_bind_v1"));
    api_->trace_recent = reinterpret_cast<decltype(api_->trace_recent)>(library_.resolve("retro_kegarefusion_trace_recent_v1"));
    api_->trace_capabilities = reinterpret_cast<decltype(api_->trace_capabilities)>(library_.resolve("retro_kegarefusion_trace_capabilities_v1"));
    api_->trace_decode = reinterpret_cast<decltype(api_->trace_decode)>(library_.resolve("retro_kegarefusion_trace_decode_v1"));
    api_->debug_connect = reinterpret_cast<decltype(api_->debug_connect)>(library_.resolve("retro_kegarefusion_debug_connect"));
    api_->debug_targets = reinterpret_cast<decltype(api_->debug_targets)>(library_.resolve("retro_kegarefusion_debug_targets_v2"));
    api_->debug_connect_v2 = reinterpret_cast<decltype(api_->debug_connect_v2)>(library_.resolve("retro_kegarefusion_debug_connect_v2"));
    api_->debug_register_writable = reinterpret_cast<decltype(api_->debug_register_writable)>(library_.resolve("retro_kegarefusion_debug_register_writable_v2"));
    api_->debug_write_register = reinterpret_cast<decltype(api_->debug_write_register)>(library_.resolve("retro_kegarefusion_debug_write_register_v2"));
    api_->debug_state = reinterpret_cast<decltype(api_->debug_state)>(library_.resolve("retro_kegarefusion_debug_state"));
    api_->debug_peek = reinterpret_cast<decltype(api_->debug_peek)>(library_.resolve("retro_kegarefusion_debug_peek"));
    api_->debug_disassemble = reinterpret_cast<decltype(api_->debug_disassemble)>(library_.resolve("retro_kegarefusion_debug_disassemble"));
    api_->inspect_info = reinterpret_cast<decltype(api_->inspect_info)>(library_.resolve("retro_kegarefusion_inspect_info"));
    api_->inspect_read = reinterpret_cast<decltype(api_->inspect_read)>(library_.resolve("retro_kegarefusion_inspect_read"));
    api_->inspect_writable = reinterpret_cast<decltype(api_->inspect_writable)>(library_.resolve("retro_kegarefusion_inspect_writable"));
    api_->inspect_write = reinterpret_cast<decltype(api_->inspect_write)>(library_.resolve("retro_kegarefusion_inspect_write"));
    api_->debug_masks = reinterpret_cast<decltype(api_->debug_masks)>(library_.resolve("retro_kegarefusion_debug_masks"));
    api_->debug_backdrop = reinterpret_cast<decltype(api_->debug_backdrop)>(library_.resolve("retro_kegarefusion_debug_backdrop"));
    api_->multitap = reinterpret_cast<decltype(api_->multitap)>(library_.resolve("retro_kegarefusion_multitap"));
    api_->configure_controllers = reinterpret_cast<decltype(api_->configure_controllers)>(library_.resolve("retro_kegarefusion_controllers"));
    api_->heartbeat = reinterpret_cast<decltype(api_->heartbeat)>(library_.resolve("retro_kegarefusion_heartbeat"));
    api_->heartbeat_manual = reinterpret_cast<decltype(api_->heartbeat_manual)>(library_.resolve("retro_kegarefusion_heartbeat_manual"));
    api_->input_map = reinterpret_cast<decltype(api_->input_map)>(library_.resolve("retro_kegarefusion_input_map"));
    api_->jcart = reinterpret_cast<decltype(api_->jcart)>(library_.resolve("retro_kegarefusion_jcart"));
    api_->debug_gain = reinterpret_cast<decltype(api_->debug_gain)>(library_.resolve("retro_kegarefusion_debug_gain"));
    api_->debug_capabilities = reinterpret_cast<decltype(api_->debug_capabilities)>(library_.resolve("retro_kegarefusion_debug_capabilities"));
    api_->native_video_size = reinterpret_cast<decltype(api_->native_video_size)>(library_.resolve("retro_kegarefusion_native_video_size"));
    api_->input_viewport = reinterpret_cast<decltype(api_->input_viewport)>(library_.resolve("retro_kegarefusion_input_viewport"));
    api_->sprite_hint_enable = reinterpret_cast<decltype(api_->sprite_hint_enable)>(library_.resolve("retro_kegarefusion_sprite_hint_enable"));
    api_->sprite_hint = reinterpret_cast<decltype(api_->sprite_hint)>(library_.resolve("retro_kegarefusion_sprite_hint"));
    api_->recording_video = reinterpret_cast<decltype(api_->recording_video)>(library_.resolve("retro_kegarefusion_recording_video"));
    api_->recording_frame = reinterpret_cast<decltype(api_->recording_frame)>(library_.resolve("retro_kegarefusion_recording_frame"));
    api_->get_cd_header = reinterpret_cast<decltype(api_->get_cd_header)>(library_.resolve("retro_kegarefusion_cd_header"));
    api_->megald_sides = reinterpret_cast<decltype(api_->megald_sides)>(library_.resolve("retro_kegarefusion_megald_sides"));
    api_->megald_side = reinterpret_cast<decltype(api_->megald_side)>(library_.resolve("retro_kegarefusion_megald_side"));
    api_->megald_select_side = reinterpret_cast<decltype(api_->megald_select_side)>(library_.resolve("retro_kegarefusion_megald_select_side"));
    api_->cheat_reset = reinterpret_cast<decltype(api_->cheat_reset)>(library_.resolve("retro_cheat_reset"));
    api_->cheat_set = reinterpret_cast<decltype(api_->cheat_set)>(library_.resolve("retro_cheat_set"));
    api_->invalidate_code = reinterpret_cast<decltype(api_->invalidate_code)>(library_.resolve("retro_kegarefusion_invalidate_code"));
    api_->preserve_header_checksum = reinterpret_cast<decltype(api_->preserve_header_checksum)>(
        library_.resolve("retro_kegarefusion_preserve_header_checksum"));
    api_->manage_bram = reinterpret_cast<decltype(api_->manage_bram)>(library_.resolve("kegarefusion_manage_bram"));
    api_->get_bram = reinterpret_cast<decltype(api_->get_bram)>(library_.resolve("kegarefusion_get_bram"));
    api_->get_bram_raw = reinterpret_cast<decltype(api_->get_bram_raw)>(library_.resolve("retro_kegarefusion_get_bram_raw"));
    api_->state_abi = reinterpret_cast<decltype(api_->state_abi)>(library_.resolve("kegarefusion_state_abi"));
    api_->recording_abi = reinterpret_cast<decltype(api_->recording_abi)>(library_.resolve("retro_kegarefusion_recording_abi"));
    api_->network_state_abi = reinterpret_cast<decltype(api_->network_state_abi)>(library_.resolve("retro_kegarefusion_network_state_abi"));
    api_->sms_pause_state_version = reinterpret_cast<decltype(api_->sms_pause_state_version)>(
        library_.resolve("retro_kegarefusion_sms_pause_state_version"));
    api_->sms_irata_flash_active = reinterpret_cast<decltype(api_->sms_irata_flash_active)>(
        library_.resolve("retro_kegarefusion_sms_irata_flash_active"));
    refreshRecordingIdentity();
    api_->set_paprium_music = reinterpret_cast<decltype(api_->set_paprium_music)>(library_.resolve("retro_kegarefusion_set_paprium_music"));
    api_->paprium_import_legacy = reinterpret_cast<decltype(api_->paprium_import_legacy)>(library_.resolve("retro_kegarefusion_paprium_import_legacy"));
    api_->paprium_active = reinterpret_cast<decltype(api_->paprium_active)>(library_.resolve("retro_kegarefusion_paprium_active"));
    api_->paprium_cd_active = reinterpret_cast<decltype(api_->paprium_cd_active)>(library_.resolve("retro_kegarefusion_paprium_cd_active"));
    if (api_->manage_bram && api_->get_bram && api_->state_abi &&
        QByteArray(api_->state_abi()) == "kegarefusion-gpx-f27655b-battery-v1") {
        // This extension only exposes battery memory; the pinned core's state
        // layout is unchanged. Keep existing quick states compatible.
#ifdef Q_OS_WIN
        coreHash_ = QByteArray::fromHex("c48159c8f49c4266e872077eb5c461471ab63cb7555d2eb7a8df4768b69ebe8a");
#else
        coreHash_ = QByteArray::fromHex("34f2639a8980394875078be54aa6ba0750b8d40a26b7b07eeda4f85f5756d56f");
#endif
        api_->manage_bram(true);
    } else {
        api_->get_bram = nullptr;
        api_->manage_bram = nullptr;
    }
    if (api_->api_version() != RETRO_API_VERSION) { error = Localization::text(QStringLiteral("Несовместимая версия API ядра.")); return false; }
    LibretroHost* expected = nullptr;
    if (linkParent_ ? coreOwner.load() != linkParent_ : !coreOwner.compare_exchange_strong(expected, this)) {
        error = Localization::text(QStringLiteral("В приложении уже работает экземпляр ядра.")); return false;
    }
    active_ = this;
    api_->set_environment(environment);
    api_->set_video_refresh(video);
    api_->set_audio_sample(audioSample);
    api_->set_audio_sample_batch(audioBatch);
    api_->set_input_poll(inputPoll);
    api_->set_input_state(inputState);
    api_->init();
    if (api_->sprite_hint_enable) api_->sprite_hint_enable(spriteOwnershipEnabled_);
    if (api_->set_paprium_music)
        api_->set_paprium_music(papriumMusicRead, &papriumMusic_);
    initialized_ = true;
    return true;
}
unsigned LibretroHost::megaLdSideCount() const {
    if (!isMegaLd() || !api_->megald_sides || !api_->megald_side || !api_->megald_select_side) return 0;
    const unsigned count = api_->megald_sides();
    return count <= MEGALD_MEDIA_MAX_SIDES ? count : 0;
}
int LibretroHost::discIndex() const {
    if (!isMegaLd() || !api_->megald_sides || !api_->megald_side || !api_->megald_select_side) return discIndex_;
    const unsigned count = megaLdSideCount(), index = api_->megald_side();
    return index < count ? int(index) : -1;
}
QStringList LibretroHost::discPaths() const {
    QStringList result;
    if (isCd()) for (const auto& disc : discs_) result.append(disc.path);
    else if (isMegaLd()) {
        const unsigned count = megaLdSideCount();
        for (unsigned i=0; i<count; ++i) result.append(gamePath_);
    }
    return result;
}
bool LibretroHost::discEjected() const {
    return isCd() && disk_.get_eject_state && disk_.get_eject_state();
}
bool LibretroHost::checkDiscBios(const DiscImage& image, QString& error, const QString& biosDirectory, const std::array<QString,3>* selections) const {
    const QString directory = biosDirectory.isEmpty() ? dataFolder(QStringLiteral("bios")) : biosDirectory;
    int region = image.region;
    const auto found = optionOverrides_.find("genesis_plus_gx_region_detect");
    if (found != optionOverrides_.end()) {
        if (found->second == "ntsc-j") region = 1;
        else if (found->second == "ntsc-u") region = 2;
        else if (found->second == "pal") region = 3;
    }
    const auto selected = [&](int id) {
        return selections ? (*selections)[id-1] : biosDirectory.isEmpty()
            ? cdBiosSelection_[id-1] : SegaCdBios::selection(dataPath_,id);
    };
    if (region) return !SegaCdBios::resolveInDirectory(directory,region,error,selected(region)).isEmpty();
    // CHD's compressed header is decoded by the core. At least one installed
    // BIOS is needed; a failed core load reports the available region statuses.
    for (int candidate : {1,2,3}) if (!SegaCdBios::resolveInDirectory(directory,candidate,error,selected(candidate)).isEmpty()) { error.clear(); return true; }
    error = Localization::text(QStringLiteral("Не найден BIOS Sega CD. Импортируйте BIOS через Настройки → Настройки эмулятора… → BIOS → Sega CD."));
    return false;
}
void LibretroHost::setDiscIdentity() {
    const QFileInfo info(discs_[discIndex_].runtimePath);
    encodedGamePath_ = QDir::toNativeSeparators(info.absoluteFilePath()).toUtf8();
    contentDirectory_ = QDir::toNativeSeparators(info.absolutePath()).toUtf8();
    contentBaseName_ = info.completeBaseName().toUtf8();
    contentExtension_ = info.suffix().toLower().toUtf8();
    contentInfo_ = {};
    contentInfo_.full_path = encodedGamePath_.constData();
    contentInfo_.dir = contentDirectory_.constData();
    contentInfo_.name = contentBaseName_.constData();
    contentInfo_.ext = contentExtension_.constData();
    // Disc CPU states also depend on the selected region and installed BIOS.
    // Keep them separate from states made with another boot ROM/region.
    const QFileInfo original(discs_[discIndex_].path);
    gameKey_ = readableSaveStem(original.fileName());
    legacyGameKey_.clear(); // Never read/hash the whole disc to locate old saves.
    QByteArray identity = QByteArrayLiteral("KegaRefusion-CD-name-v1:") + original.completeBaseName().toUtf8() + '\0';
    const auto region = optionOverrides_.find("genesis_plus_gx_region_detect");
    identity += region == optionOverrides_.end() ? QByteArray("auto") : region->second;
    identity += '\0';
    for (int i=0; i<3; ++i) {
        QFile bios(resolvedBiosPath(dataFolder(QStringLiteral("bios")),QString::fromLatin1(biosRoleNames[i]),cdBiosSelection_));
        identity += !bios.fileName().isEmpty() && bios.open(QIODevice::ReadOnly) && bios.size() == 131072
            ? digest(bios.read(131073)) : QByteArray(32,'\0');
    }
    romHash_ = digest(identity);
}
bool LibretroHost::refreshDiscFiles(QString& error) {
    if (!linkParent_) CoreFileSystem::clearVirtualFiles();
    for (auto& disc : discs_) if (!DiscMedia::prepare(disc,dataPath_,error)) return false;
    return true;
}
bool LibretroHost::registerDiscs(QString& error) {
    if (!disk_.get_num_images || !disk_.set_eject_state || !disk_.get_eject_state ||
        !disk_.set_image_index || !disk_.replace_image_index || !disk_.add_image_index ||
        !disk_.get_num_images()) {
        error = Localization::text(QStringLiteral("Ядро не распознало образ Sega CD.")); return false;
    }
    CoreFileSystem::clearError();
    if (!disk_.set_eject_state(true)) { error = Localization::text(QStringLiteral("Не удалось открыть привод.")); return false; }
    for (int i = 0; i < discs_.size(); ++i) {
        if (unsigned(i) >= disk_.get_num_images() && !disk_.add_image_index()) {
            error = Localization::text(QStringLiteral("Не удалось добавить диск.")); return false;
        }
        // A freshly loaded disc 0 is already mounted. Replacing/selecting it
        // again would reopen every audio track and repeat MP3 indexing.
        if (i == 0 && discIndex_ == 0) continue;
        const auto path = QDir::toNativeSeparators(discs_[i].runtimePath).toUtf8();
        retro_game_info game{}; game.path = path.constData();
        if (!disk_.replace_image_index(unsigned(i),&game)) {
            error = Localization::text(QStringLiteral("Не удалось подключить диск: %1")).arg(discs_[i].path); return false;
        }
    }
    if ((discIndex_ != 0 && !disk_.set_image_index(unsigned(discIndex_))) || !disk_.set_eject_state(false)) {
        error = Localization::text(QStringLiteral("Не удалось закрыть привод Sega CD.")); return false;
    }
    if (!CoreFileSystem::lastError().isEmpty()) { error = CoreFileSystem::lastError(); return false; }
    return true;
}
bool LibretroHost::loadCd(const QString& path, QString& error) {
    QVector<DiscImage> images;
    if (!DiscMedia::read(path,images,error) ||
        !checkDiscBios(images.first(),error,DataFolders::path(dataPath_,QStringLiteral("bios")))) return false;
    if (!initialize(error)) return false;
    if (!checkSelectedCd32xRamCart(error)) return false;
    const bool needs32x = images.first().needs32x;
    if (needs32x || x32Mode_ == ExpansionMode::Connected) {
        if (!api_->features || !(api_->features() & 1u)) {
            error = Localization::text(QStringLiteral("Этот диск требует CD32X, но загруженное ядро не поддерживает 32X."));
            return false;
        }
    }
    if (loaded_ && !flushSaveRam(error)) return false;
    unload();
    if (!selectDataFolders(error)) return false;
    discs_ = images; discIndex_ = 0;
    // A disc set owns one backup memory for its whole session, including
    // tray changes and power cycles. Use the original playlist/image name.
    if (perGameCdBackup_) {
        const QString directory = QDir(dataFolder(QStringLiteral("saves"))).filePath(readableSaveStem(QFileInfo(path).fileName()));
        cdSavePath_ = QDir::toNativeSeparators(directory).toUtf8();
        // Older cores write BRAM themselves and require the directory up front.
        if (!api_->get_bram && !QDir().mkpath(directory)) {
            error = Localization::text(QStringLiteral("Не удалось создать папку сохранений: %1")).arg(directory);
            unload(); return false;
        }
    }
    if (!refreshDiscFiles(error)) { unload(); return false; }
    CoreFileSystem::clearError();
    setDiscIdentity();
    retro_game_info game{}; game.path = encodedGamePath_.constData();
    contentInfoActive_ = true;
    if (!applyPowerOnOptions(error)) { contentInfoActive_ = false; unload(); return false; }
    const bool accepted = api_->load_game(&game);
    contentInfoActive_ = false;
    if (!accepted) {
        error = Localization::text(QStringLiteral("Не удалось загрузить Sega CD. Проверьте образ, дорожки и BIOS региона.\n%1\n%2\n%3"))
            .arg(SegaCdBios::statusInDirectory(dataFolder(QStringLiteral("bios")),1),
                 SegaCdBios::statusInDirectory(dataFolder(QStringLiteral("bios")),2),
                 SegaCdBios::statusInDirectory(dataFolder(QStringLiteral("bios")),3));
        unload(); return false;
    }
    loaded_ = true;
    if (!applyGameGearLcd(error) || !applyScreenBorders(error)) { unload(); return false; }
    snapshot32xBios();
    setDebugBackdrop(debugBackdrop_);
    refreshRecordingIdentity();
    if (!CoreFileSystem::lastError().isEmpty()) { error = CoreFileSystem::lastError(); unload(); return false; }
    gamePath_ = QFileInfo(path).absoluteFilePath(); contentName_ = QFileInfo(path).fileName();
    api_->get_system_av_info(&av_);
    if (!validAvInfo(av_) || !registerDiscs(error)) {
        if (error.isEmpty()) error = Localization::text(QStringLiteral("Некорректные параметры Sega CD."));
        unload(); return false;
    }
    applyControllerPorts(true);
    rememberEmptyCdBackup();
    saveMemorySizes_.fill(0);
    loadCheats();
    if (linkRequested_ && !startLinkedPair(error)) { unload(); return false; }
    return true;
}
void LibretroHost::setMegaLdIdentity() {
    gameKey_ = readableSaveStem(QFileInfo(gamePath_).fileName());
    legacyGameKey_.clear();
    QByteArray identity = QByteArrayLiteral("KegaRefusion-MegaLD-v1:") + megaLdMediaIdentity_;
    identity += biosFingerprint(dataFolder(QStringLiteral("bios")),QString::fromLatin1(biosRoleNames[megaLdRegion_+5]),false).toLatin1();
    romHash_ = digest(identity);
}
bool LibretroHost::loadMegaLd(const QString& path, QString& error) {
    const QFileInfo original(path);
    const auto encoded = QDir::toNativeSeparators(original.absoluteFilePath()).toUtf8();
    if (encoded.size() >= 4096) { error = Localization::text(QStringLiteral("Слишком длинный путь для ядра эмуляции: %1")).arg(path); return false; }
    char detail[512]{};
    std::unique_ptr<megald_media,decltype(&megald_media_close)> media(
        megald_media_open(encoded.constData(),detail,sizeof(detail)),megald_media_close);
    if (!media) { error = Localization::text(QStringLiteral("Не удалось открыть MegaLD: %1")).arg(QString::fromUtf8(detail)); return false; }
    const auto* metadata = megald_media_get_info(media.get());
    if (metadata && !std::strcmp(metadata->system,"LDROM2")) {
        error = Localization::text(QStringLiteral("Диски NEC PAC (LD-ROM²) не поддерживаются.")); return false;
    }
    if (!metadata || std::strcmp(metadata->system,"MegaLD")) {
        error = Localization::text(QStringLiteral("Этот MMI не является образом Sega MegaLD.")); return false;
    }
    const int region = !std::strcmp(metadata->region,"J") ? 1 : !std::strcmp(metadata->region,"U") ? 2 : 0;
    if (!region) { error = Localization::text(QStringLiteral("Неподдерживаемый регион MegaLD.")); return false; }
    if (SegaLdBios::resolveInDirectory(DataFolders::path(dataPath_,QStringLiteral("bios")),region,error).isEmpty()) return false;
    // A bounded identity for states/recordings. Never read or hash a whole MMI.
    QCryptographicHash identity(QCryptographicHash::Sha256);
    identity.addData(QByteArrayLiteral("KRMOV-MEGALD1"));
    identity.addData(QByteArray(metadata->name)); identity.addData(QByteArray(metadata->region));
    identity.addData(QByteArray(metadata->catalog_id));
    QFile source(original.absoluteFilePath());
    if (!source.open(QIODevice::ReadOnly) || source.size() <= 0) {
        error = Localization::text(QStringLiteral("Не удалось открыть игру: %1")).arg(source.errorString()); return false;
    }
    const qint64 size = source.size();
    identity.addData(QByteArray::number(size));
    constexpr qint64 sample = 64 * 1024;
    const QByteArray first = source.read(std::min(size,sample));
    if (first.size() != std::min(size,sample)) { error = Localization::text(QStringLiteral("Не удалось прочитать заголовок MegaLD.")); return false; }
    identity.addData(first);
    if (size > sample) {
        if (!source.seek(size-sample)) { error = source.errorString(); return false; }
        const QByteArray last = source.read(sample);
        if (last.size() != sample) { error = source.errorString(); return false; }
        identity.addData(last);
    }
    source.close(); media.reset();
    if (!initialize(error)) return false;
    if (!api_->features || !(api_->features() & 0x40u)) {
        error = Localization::text(QStringLiteral("Загруженное ядро не поддерживает MegaLD.")); return false;
    }
    if (loaded_ && !flushSaveRam(error)) return false;
    unload();
    if (!selectDataFolders(error)) return false;
    megaLd_ = true; megaLdRegion_ = region; megaLdMediaIdentity_ = identity.result();
    gamePath_ = original.absoluteFilePath(); contentName_ = original.fileName();
    encodedGamePath_ = encoded;
    contentDirectory_ = QDir::toNativeSeparators(original.absolutePath()).toUtf8();
    contentBaseName_ = original.completeBaseName().toUtf8(); contentExtension_ = "mmi";
    contentInfo_ = {}; contentInfo_.full_path = encodedGamePath_.constData();
    contentInfo_.dir = contentDirectory_.constData(); contentInfo_.name = contentBaseName_.constData();
    contentInfo_.ext = contentExtension_.constData();
    if (perGameCdBackup_) {
        const auto directory = QDir(dataFolder(QStringLiteral("saves"))).filePath(readableSaveStem(original.fileName()));
        cdSavePath_ = QDir::toNativeSeparators(directory).toUtf8();
        if (!api_->get_bram && !QDir().mkpath(directory)) {
            error = Localization::text(QStringLiteral("Не удалось создать папку сохранений: %1")).arg(directory); unload(); return false;
        }
    }
    CoreFileSystem::clearError(); setMegaLdIdentity();
    retro_game_info game{}; game.path = encodedGamePath_.constData();
    contentInfoActive_ = true;
    if (!applyPowerOnOptions(error)) { contentInfoActive_ = false; unload(); return false; }
    const bool accepted = api_->load_game(&game);
    contentInfoActive_ = false;
    if (!accepted) {
        error = Localization::text(QStringLiteral("Ядро не смогло загрузить MegaLD. Проверьте образ MMI и BIOS PAC-S."));
        if (!CoreFileSystem::lastError().isEmpty()) error += QLatin1Char('\n') + CoreFileSystem::lastError();
        unload(); return false;
    }
    loaded_ = true;
    if (!applyGameGearLcd(error) || !applyScreenBorders(error)) { unload(); return false; }
    setDebugBackdrop(debugBackdrop_); refreshRecordingIdentity();
    api_->get_system_av_info(&av_);
    if (!validAvInfo(av_)) {
        error = Localization::text(QStringLiteral("Ядро вернуло некорректные параметры видео/звука.")); unload(); return false;
    }
    applyControllerPorts(true); saveMemorySizes_.fill(0); rememberEmptyCdBackup(); loadCheats();
    if (linkRequested_ && !startLinkedPair(error)) { unload(); return false; }
    return true;
}
bool LibretroHost::setDiscEjected(bool ejected, QString& error, bool* timelineChanged) {
    ++inspectionGeneration_;
    error.clear();
    if (timelineChanged) *timelineChanged = false;
    if (isCd() && disk_.get_eject_state && discEjected() == ejected) return true;
    if (isCd() && disk_.set_eject_state && timelineChanged) *timelineChanged = true;
    if (!isCd() || !disk_.set_eject_state || !disk_.set_eject_state(ejected)) {
        error = Localization::text(QStringLiteral("Не удалось изменить состояние привода Sega CD.")); return false;
    }
    audio_.clear(); return true;
}
bool LibretroHost::selectDisc(int index, QString& error, bool* timelineChanged) {
    ++inspectionGeneration_;
    error.clear();
    if (timelineChanged) *timelineChanged = false;
    if (isMegaLd()) {
        const unsigned count = megaLdSideCount();
        if (!count) { error = Localization::text(QStringLiteral("Это ядро не поддерживает смену сторон MegaLD.")); return false; }
        if (index < 0 || unsigned(index) >= count) {
            error = Localization::text(QStringLiteral("Неверный номер стороны MegaLD.")); return false;
        }
        if (index == discIndex()) return true;
        if (!api_->megald_select_side(unsigned(index)) || discIndex() != index) {
            error = Localization::text(QStringLiteral("Не удалось выбрать сторону %1 MegaLD.")).arg(index+1); return false;
        }
        if (timelineChanged) *timelineChanged = true;
        audio_.clear();
        // The mounted image and save/state namespace belong to the entire MMI.
        // Side selection only operates the native tray; it does not reset CPUs.
        return true;
    }
    if (!isCd() || index < 0 || index >= discs_.size()) {
        error = Localization::text(QStringLiteral("Неверный номер диска.")); return false;
    }
    if (discs_[index].needs32x && (!api_->features || !(api_->features() & 2u))) {
        error = Localization::text(QStringLiteral("Для CD32X откройте образ через «Открыть игру».")); return false;
    }
    if (!DiscMedia::unchanged(discs_[index],error)) return false;
    if (index == discIndex_ && !discEjected()) return true;
    CoreFileSystem::clearError();
    const auto state = serialize();
    const bool wasEjected = discEjected();
    if (timelineChanged) *timelineChanged = true;
    if (!setDiscEjected(true,error)) return false;
    if (!disk_.set_image_index(unsigned(index)) || !CoreFileSystem::lastError().isEmpty()) {
        disk_.set_image_index(unsigned(discIndex_));
        if (!state.isEmpty()) unserialize(state);
        disk_.set_eject_state(wasEjected);
        error = Localization::text(QStringLiteral("Ядро не смогло прочитать выбранный диск.")); return false;
    }
    discIndex_ = index; setDiscIdentity();
    achievementHashCache_.clear();
    loadCheats();
    return setDiscEjected(false,error);
}
bool LibretroHost::changeDisc(const QString& path, QString& error, bool* timelineChanged) {
    ++inspectionGeneration_;
    error.clear();
    if (timelineChanged) *timelineChanged = false;
    if (!isCd()) { error = Localization::text(QStringLiteral("Игра Sega CD не запущена.")); return false; }
    DiscImage image;
    if (!DiscMedia::inspect(path,image,error)) return false;
    if (image.needs32x && (!api_->features || !(api_->features() & 2u))) {
        error = Localization::text(QStringLiteral("Для CD32X откройте образ через «Открыть игру».")); return false;
    }
    if (!DiscMedia::prepare(image,dataPath_,error)) return false;
    CoreFileSystem::clearError();
    const auto previous = discs_[discIndex_];
    const auto state = serialize();
    const bool wasEjected = discEjected();
    if (timelineChanged) *timelineChanged = true;
    if (!setDiscEjected(true,error)) return false;
    const auto encoded = QDir::toNativeSeparators(image.runtimePath).toUtf8();
    retro_game_info game{}; game.path = encoded.constData();
    if (!disk_.replace_image_index(unsigned(discIndex_),&game) || !CoreFileSystem::lastError().isEmpty()) {
        const auto oldPath = QDir::toNativeSeparators(previous.runtimePath).toUtf8(); game.path = oldPath.constData();
        const bool restored = disk_.replace_image_index(unsigned(discIndex_),&game);
        if (restored && !state.isEmpty()) unserialize(state);
        disk_.set_eject_state(restored ? wasEjected : true);
        QString ignored; refreshDiscFiles(ignored);
        error = Localization::text(QStringLiteral("Не удалось вставить диск. %1")).arg(restored ? Localization::text(QStringLiteral("Предыдущий диск восстановлен.")) : Localization::text(QStringLiteral("Привод оставлен открытым.")));
        return false;
    }
    discs_[discIndex_] = image;
    achievementHashCache_.clear();
    if (!refreshDiscFiles(error)) return false;
    setDiscIdentity();
    loadCheats();
    return setDiscEjected(false,error);
}
bool LibretroHost::load(const QString& path, QString& error, int archiveIndex,
                        const RomArchive::Entry* archiveEntry, bool allowPatches) {
    error.clear();
    if (QFileInfo(path).suffix().compare("mmi",Qt::CaseInsensitive) == 0) return loadMegaLd(path,error);
    if (DiscMedia::isDisc(path)) return loadCd(path,error);
    const QFileInfo info(path);
    QString name = info.fileName();
    QByteArray content;
    if (RomArchive::isArchive(path)) {
        RomArchive::Entry selected;
        if (archiveEntry) {
            // The UI already validated/listed this archive. Extraction still
            // revalidates the selected index, name and size against the file.
            selected = *archiveEntry;
        } else {
            const auto entries = RomArchive::list(path, &error);
            if (!error.isEmpty()) return false;
            auto found = std::find_if(entries.begin(), entries.end(), [archiveIndex](const auto& e) {
                return e.index == archiveIndex;
            });
            if (archiveIndex < 0 && entries.size() == 1) found = entries.begin();
            if (found == entries.end()) {
                error = entries.isEmpty() ? Localization::text(QStringLiteral("В архиве нет поддерживаемых игр.")) :
                    Localization::text(QStringLiteral("Выберите игру внутри архива."));
                return false;
            }
            selected = *found;
        }
        name = selected.name;
        content = RomArchive::extract(path, selected, &error);
        if (!error.isEmpty()) return false;
    } else {
        QFile file(info.absoluteFilePath());
        if (!file.open(QIODevice::ReadOnly)) { error = Localization::text(QStringLiteral("Не удалось открыть игру: %1")).arg(file.errorString()); return false; }
        const qint64 fileSize = file.size();
        if (fileSize < 512 || fileSize > CartridgeLimits::MaxRomSize) {
            error = Localization::text(QStringLiteral("Некорректный размер ROM (ожидается от 512 байт до 128 МиБ).")); return false;
        }
        // Bound the read even if another process grows the file after sizing.
        content = file.read(fileSize + 1);
        if (content.size() != fileSize || file.size() != fileSize) { error = Localization::text(QStringLiteral("ROM прочитан не полностью.")); return false; }
    }
    const auto ext = QFileInfo(name).suffix().toLower();
    const QStringList supported{"md", "gen", "bin", "atf", "smd", "smp", "sms", "gg", "sg", "sc", "68k", "32x", "pco"};
    if (!supported.contains(ext) || content.size() < 512 || content.size() > CartridgeLimits::MaxRomSize) {
        error = Localization::text(QStringLiteral("Неподдерживаемый картридж или неверный размер ROM.")); return false;
    }
    QStringList appliedPatches;
    if (autoApplyPatches_ && allowPatches && !RomPatchSet::apply(content, path, name,
            DataFolders::path(dataPath_, QStringLiteral("patches")), appliedPatches, error)) return false;
    if (content.size() < 512 || content.size() > CartridgeLimits::MaxRomSize) {
        error = Localization::text(QStringLiteral("Неподдерживаемый картридж или неверный размер ROM.")); return false;
    }
    // Resolve hardware from final patched bytes, before checksum/attachment options.
    const auto sourceRomHash = digest(content);
    const unsigned sc = scCartridgeProfile(ext,content);
    const auto* picoIdentity = PicoCartridge::identify(content);
    const bool pico = !sc && (ext == "pco" || PicoCartridge::header(content) || picoIdentity);
    const bool firecore = !sc && !pico && CartridgeProfile::firecore(ext, content, sourceRomHash);
    const auto encodedPath = QDir::toNativeSeparators(info.absoluteFilePath()).toUtf8();
    if (!initialize(error)) return false;
    if (sc && !api_->sc_input) {
        error=Localization::text(QStringLiteral("Для SC-3000 требуется обновлённое ядро."));
        return false;
    }
    if (firecore && (!api_->features || !(api_->features() & 0x80u))) {
        error = Localization::text(QStringLiteral("Для Firecore требуется обновлённое ядро."));
        return false;
    }
    // Some prototypes declare a Genesis cartridge but start with Sega's 32X
    // bootstrap. Match its reset vector and the adapter ID check together.
    const auto header32x = [&content](int layout) {
        const auto matches = [&](qsizetype offset, QByteArrayView bytes) {
            for (char expected : bytes) {
                const qsizetype physical = layout == 2 ? 512 + offset / 2 + ((offset & 1) ? 0 : 0x2000)
                                                      : layout == 1 ? (offset ^ 1) : offset;
                if (physical >= content.size() || content[physical] != expected) return false;
                ++offset;
            }
            return true;
        };
        return matches(0x100, "SEGA 32X") ||
            (matches(4, QByteArrayView("\x00\x00\x03\xf0", 4)) &&
             matches(0x40c, QByteArrayView("\x0c\xad" "MARS" "\x30\xec", 8)));
    };
    const bool smdLayout = content.size() >= 512 + 0x4000 &&
        ((content.size() / 512) & 1) && !(content.size() % 512) && !((content.size() - 512) % 0x4000);
    const bool needs32x = !sc && !pico && !firecore && (ext == "32x" || header32x(0) || header32x(1) || (smdLayout && header32x(2)));
    // A Mini 2 PROTO MEGA cartridge owns its hardware configuration.
    // The core independently validates the exact revision before enabling MDP.
    const bool mdp = !sc && !pico && !firecore && !needs32x &&
        QByteArrayView(content).sliced(0x100, 16) == QByteArrayView("SEGA PROTO MEGA ");
    const bool mdCartridge = !sc && !pico && !firecore && !mdp && ext != "sms" && ext != "gg" && ext != "sg";
    if (needs32x || (x32Mode_ == ExpansionMode::Connected && mdCartridge)) {
        if (!api_->features || !(api_->features() & 1u)) {
            error = Localization::text(QStringLiteral("Это ядро ещё не поддерживает 32X."));
            return false;
        }
    }
    if (cdMode_ == ExpansionMode::Connected && mdCartridge && content.size() > 8 * 1024 * 1024) {
        error = Localization::text(QStringLiteral("Подключение Sega CD для этого картриджа не поддерживается: размер ROM больше 8 МиБ."));
        return false;
    }
    if (cdMode_ == ExpansionMode::Connected && mdCartridge &&
        !checkDiscBios(DiscImage{}, error, DataFolders::path(dataPath_,QStringLiteral("bios")))) return false;
    // Preserve the previous game's battery saves before switching content.
    if (loaded_ && !flushSaveRam(error)) return false;
    unload();
    if (!selectDataFolders(error)) return false;
    content_ = std::move(content);
    appliedPatches_ = std::move(appliedPatches);
    contentNeeds32x_ = needs32x;
    contentFirecore_ = firecore;
    contentMdp_ = mdp;
    scProfile_ = sc;
    picoProfile_ = pico ? PicoCartridge::configuration(picoIdentity) : 0;
    picoRomHash_ = pico ? sourceRomHash : QByteArray{};
    if(pico && (!api_->pico_profile || !api_->pico_input)) {
        error=Localization::text(QStringLiteral("Для Sega Pico требуется обновлённое ядро."));return false;
    }
    if(api_->pico_profile)api_->pico_profile(picoProfile_);
    encodedGamePath_ = encodedPath;
    contentDirectory_ = QDir::toNativeSeparators(info.absolutePath()).toUtf8();
    contentBaseName_ = QFileInfo(name).completeBaseName().toUtf8();
    // Source path/member names stay intact; GET_GAME_INFO_EXT carries the profile.
    contentExtension_ = sc ? QByteArrayLiteral("sg") : firecore ? QByteArrayLiteral("atf") : ext.toUtf8();
    archiveMember_ = name.toUtf8();
    const bool archived = RomArchive::isArchive(path);
    prepareCoreContent();
    contentInfo_ = {};
    contentInfo_.full_path = archived ? nullptr : encodedGamePath_.constData();
    contentInfo_.archive_path = archived ? encodedGamePath_.constData() : nullptr;
    contentInfo_.archive_file = archived ? archiveMember_.constData() : nullptr;
    contentInfo_.dir = contentDirectory_.constData();
    contentInfo_.name = contentBaseName_.constData();
    contentInfo_.ext = sc ? "sc" : needs32x ? "32x" : contentExtension_.constData();
    contentInfo_.data = coreContent_.constData();
    contentInfo_.size = size_t(coreContent_.size());
    contentInfo_.file_in_archive = archived;
    contentInfo_.persistent_data = false;
    retro_game_info game{};
    game.path = encodedGamePath_.constData();
    game.data = discs_.isEmpty() && !megaLd_ ? coreContent_.constData() : nullptr;
    game.size = size_t(coreContent_.size());
    contentInfoActive_ = true;
    if (!applyPowerOnOptions(error)) { contentInfoActive_ = false; unload(); return false; }
    const bool accepted = api_->load_game(&game);
    contentInfoActive_ = false;
    if (!accepted) { error = Localization::text(QStringLiteral("Genesis Plus GX не смог загрузить ROM.")); contentInfo_ = {}; coreContent_.clear(); content_.clear(); return false; }
    loaded_ = true;
    if (!applyGameGearLcd(error) || !applyScreenBorders(error)) { unload(); return false; }
    snapshot32xBios();
    setDebugBackdrop(debugBackdrop_);
    refreshRecordingIdentity();
    gamePath_ = info.absoluteFilePath();
    if (api_->set_paprium_music && api_->paprium_active && api_->paprium_active())
        papriumMusic_.configure(gamePath_);
    contentName_ = name;
    romHash_ = sourceRomHash;
    legacyGameKey_ = QString::fromLatin1(romHash_.toHex());
    gameKey_ = readableSaveStem(name);
    if (!appliedPatches_.isEmpty()) {
        gameKey_ += QStringLiteral(" [p-%1]").arg(QString::fromLatin1(romHash_.toHex().left(12)));
        // Do not import unrelated legacy saves into a newly patched game.
        legacyGameKey_.clear();
    }
    api_->get_system_av_info(&av_);
    if (!validAvInfo(av_)) {
        error = Localization::text(QStringLiteral("Ядро вернуло некорректные параметры видео/звука.")); unload(); return false;
    }
    applyControllerPorts(true);
    saveMemorySizes_[0] = isCd() || megaLd_ ? 0 : api_->get_memory_size(RETRO_MEMORY_SAVE_RAM);
    saveMemorySizes_[1] = isCd() || megaLd_ ? 0 : api_->get_memory_size(RETRO_MEMORY_RTC);
    QString saveError;
    saveRamWritable_ = restoreSaveRam(saveError);
    if (!saveRamWritable_ && message) message(saveError + Localization::text(QStringLiteral(" Автозапись отключена, чтобы не затереть существующий файл.")));
    loadCheats();
    if (linkRequested_ && !startLinkedPair(error)) { unload(); return false; }
    return true;
}
void LibretroHost::unload() {
    debugToolsBoundary(KR_TRACE_UNLOAD);
    traceStop();
    coverageStop();
    unloadDebugHooks();
    ++inspectionGeneration_;
    while (rewindPreviewDepth_) endRewindPreview();
    runClock_ = {};
    stopLinkedPair();
    debugVideoMask_ = 0; debugAudioMask_ = 0;
    for (unsigned channel=0; channel<debugAudioGains_.size(); ++channel)
        setDebugAudioGain(channel,100);
    if (initialized_ && api_->debug_masks) api_->debug_masks(0,0);
    resetAchievementMemory();
    achievementDescriptorCount_ = 0;
    achievementConsoleCache_ = 0;
    achievementHashCache_.clear();
    achievementCdHeader_.clear();
    if (loaded_) {
        QString error;
        if (!flushSaveRam(error) && message) message(error);
        clearCoreCheats();
        api_->unload_game();
    }
    papriumMusic_.clear();
    loaded_ = false;
    { QString ignored; applyGameGearLcd(ignored); }
    active32xBiosFingerprints_ = {};
    appliedPatches_.clear();
    contentNeeds32x_ = false;
    contentFirecore_ = false;
    contentMdp_ = false;
    scProfile_=0;
    picoProfile_=0;picoRomHash_.clear();
    if(api_ && api_->pico_profile)api_->pico_profile(0);
    megaLd_ = false; megaLdRegion_ = 0; megaLdMediaIdentity_.clear();
    if (!linkParent_) CoreFileSystem::clearVirtualFiles();
    discs_.clear(); discIndex_ = 0; cdSavePath_.clear();
    contentInfo_ = {}; contentInfoActive_ = false;
    content_.clear(); coreContent_.clear(); audio_.clear(); frame_ = QImage(); spriteOwnership_ = {}; gamePath_.clear(); gameKey_.clear(); legacyGameKey_.clear(); contentName_.clear(); romHash_.clear();
    buttons_.fill(0);
    controllerDevices_.fill(~0u);
    saveRamWritable_ = true;
    saveMemorySizes_.fill(0);
    batterySave_.clear(); cheats_.clear(); movieCheats_.clear(); movieCheatsActive_ = false; activeCheatCodes_.clear();
    dataFolders_.clear();

}
bool LibretroHost::frameInputPolled() const {
    if (linkPeer_ && linkPresentationRole_==2) return linkPeer_->frameInputPolled();
    return loaded_ && api_->input_polled && api_->input_polled();
}
bool LibretroHost::supportsInputPollMetrics() const { return api_->input_polled != nullptr; }
bool LibretroHost::hasCdHardware() const {
    return loaded_ && (isCd() || megaLd_ || (api_->system_hw && api_->system_hw() == 0x84) ||
                      (api_->paprium_cd_active && api_->paprium_cd_active()));
}
void LibretroHost::setExpansionDevices(ExpansionMode cd, ExpansionMode x32) {
    // Settings are pending until the next load or power cycle.
    cdMode_ = cd; x32Mode_ = x32;
}
static const char* attachmentOption(ExpansionMode mode, const char* connected, const char* disconnected) {
    switch (mode) {
    case ExpansionMode::Connected: return connected;
    case ExpansionMode::Disconnected: return disconnected;
    case ExpansionMode::Auto: return "auto";
    }
    return "auto";
}
bool LibretroHost::checkSelectedCd32xRamCart(QString& error) const {
    if (cd32xRamCart_ == Cd32xRamCart::Disabled) return true;
    const auto choices = variableValues_.find(cd32xRamCartKey);
    if (choices != variableValues_.end() && choices->second.contains(cd32xRamCartOption(cd32xRamCart_)))
        return true;
    error = Localization::text(QStringLiteral("Для ОЗУ программ CD32X требуется обновлённое ядро."));
    return false;
}
bool LibretroHost::applyPowerOnOptions(QString& error, bool applyPending) {
    // Match the native CD/32X BIOS and BRAM buffers, including the longest
    // actual leaf and this disc set's selected per-game save subdirectory.
    for (const auto& path : {
             QDir(dataFolder(QStringLiteral("bios"))).filePath(QStringLiteral("32X_M_BIOS.BIN")),
             QDir(QString::fromUtf8(activeSavePath())).filePath(QStringLiteral("128Kbit_cart.brm"))}) {
        if (QDir::toNativeSeparators(path).toUtf8().size() >= 4096) {
            error = Localization::text(QStringLiteral("Слишком длинный путь для ядра эмуляции: %1")).arg(path);
            return false;
        }
    }
    // Refresh BIOS aliases and 32X fallback masks at a power/load boundary, never during
    // emulation. Disc aliases remain mounted. The peer shares this thread's VFS.
    if (!linkParent_) for (const auto* name : biosRoleNames) {
        const QString role = QString::fromLatin1(name);
        const QString virtualPath = QDir(dataFolder(QStringLiteral("bios"))).filePath(role);
        CoreFileSystem::removeVirtualFile(virtualPath);
        const QString actual = resolvedBiosPath(dataFolder(QStringLiteral("bios")),role,cdBiosSelection_);
        if (!actual.isEmpty()) CoreFileSystem::addAlias(virtualPath,actual);
        else if (role.startsWith(QLatin1String("32X_")) || role.startsWith(QLatin1String("bios_CD_")))
            CoreFileSystem::hideFile(virtualPath);
    }
    // GX also exposes its SMS/GG boot ROMs through this switch. Only supply
    // TMSS to standalone Mega Drive cartridges, pinning the verified 2 KiB.
    if (!linkParent_ && variableValues_.count(bootRomKey)) {
        const auto directory = dataFolder(QStringLiteral("bios"));
        const auto path = QDir(directory).filePath(QLatin1String(MegaDriveBios::fileName));
        const bool automatic = !movieConfigurationActive_ && applyPending;
        const bool standalone = !content_.isEmpty() && discs_.isEmpty() && !megaLd_ &&
            !contentFirecore_ && !contentMdp_ && !picoProfile_ && !contentNeeds32x_ &&
            contentExtension_ != "sms" && contentExtension_ != "gg" && contentExtension_ != "sg" &&
            (automatic ? cdMode_ != ExpansionMode::Connected && x32Mode_ != ExpansionMode::Connected
                       : variables_["genesis_plus_gx_add_on"] != "sega/mega cd" &&
                         variables_["genesis_plus_gx_32x_add_on"] != "connected");
        const bool requested = !automatic && variables_[bootRomKey] == "enabled";
        // Movies and netplay pin the ROM by content, independent of local boot preferences.
        MegaDriveBios::Image image;
        if (standalone && (automatic || requested))
            image = MegaDriveBios::find(directory, automatic ? MegaDriveBios::selection(dataPath_) : QString());
        if (requested && image.bytes.isEmpty()) {
            error = Localization::text(QStringLiteral("BIOS записи отличаются от установленных."));
            return false;
        }
        CoreFileSystem::removeVirtualFile(path);
        if (!image.bytes.isEmpty()) CoreFileSystem::addMemoryFile(path, image.bytes);
        if (!setCoreOption(bootRomKey, image.bytes.isEmpty() ? "disabled" : "enabled", error)) return false;
    }
    // The next cartridge has not been detected yet. Never carry GG output
    // processing into another system; the local preference is applied after load.
    if (!setCoreOption("genesis_plus_gx_lcd_filter", "disabled", error)) return false;
    // Apply the border preference only after identifying the next system.
    if (variableValues_.count(screenBordersKey) &&
        !setCoreOption(screenBordersKey, "disabled", error)) return false;
    // Standalone profiles suppress external add-ons, including during movie resets.
    if (contentFirecore_ || contentMdp_ || picoProfile_ || scProfile_) {
        if (!setCoreOption("genesis_plus_gx_add_on", "none", error)) return false;
        if (variableValues_.count("genesis_plus_gx_32x_add_on") &&
            !setCoreOption("genesis_plus_gx_32x_add_on", "disconnected", error)) return false;
    }
    if (!movieConfigurationActive_ && applyPending)
        activeFirecoreDmcPcm_ = contentFirecore_ && firecoreDmcPcm_;
    if (api_->set_firecore_dmc_pcm) {
        api_->set_firecore_dmc_pcm(contentFirecore_ && activeFirecoreDmcPcm_);
    } else if (contentFirecore_ && activeFirecoreDmcPcm_) {
        error = Localization::text(QStringLiteral("Для Firecore требуется обновлённое ядро."));
        return false;
    }
    // A recording carries its own exact hardware configuration.
    if (movieConfigurationActive_ || !applyPending) return true;
    if (variableValues_.count(cd32xRamCartKey)) {
        const auto cart = discs_.isEmpty() ? Cd32xRamCart::Disabled : cd32xRamCart_;
        if (!setCoreOption(cd32xRamCartKey, cd32xRamCartOption(cart), error)) return false;
    }
    if (!setCoreOption(ym2612Key, ym2612Model(nukedYm2612_), error)) return false;
    if (!setCoreOption("genesis_plus_gx_ym2413", smsFmEnabled_ ? "enabled" : "disabled", error)) return false;
    if (megaLd_ || contentFirecore_ || contentMdp_ || picoProfile_ || scProfile_) return true;
    if (!setCoreOption("genesis_plus_gx_add_on", attachmentOption(cdMode_, "sega/mega cd", "none"), error)) return false;
    if (variableValues_.count("genesis_plus_gx_32x_add_on"))
        return setCoreOption("genesis_plus_gx_32x_add_on", attachmentOption(x32Mode_, "connected", "disconnected"), error);
    if (x32Mode_ != ExpansionMode::Connected) return true;
    error = Localization::text(QStringLiteral("Это ядро не поддерживает подключение 32X к обычным играм."));
    return false;
}
void LibretroHost::setSpriteOwnershipEnabled(bool enabled) {
    if (spriteOwnershipEnabled_ == enabled) return;
    spriteOwnershipEnabled_ = enabled;
    spriteOwnership_ = {};
    if (initialized_ && api_->sprite_hint_enable)
        api_->sprite_hint_enable(enabled);
    if (linkPeer_) {
        Activation scope(linkPeer_.get());
        linkPeer_->setSpriteOwnershipEnabled(enabled);
    }
}
void LibretroHost::runFrame(bool renderVideo, bool captureAudio) {
    if (!loaded_) return;
    if (tracer_) traceBeforeFrame();
    if (coverage_) coverageBeforeFrame();
    if (!renderVideo) {
        spriteOwnership_ = {};
        if (linkPeer_) linkPeer_->spriteOwnership_ = {};
    }
    if (runRate_ != fps()) {
        runRate_ = fps();
        ticksPerFrame_ = quint64(std::llround(4294967296.0 / runRate_));
    }
    ++runClock_.frames;
    runClock_.ticks += ticksPerFrame_;
    if (linkPair_) { runLinkedFrame(renderVideo,captureAudio); return; }
    videoEnabled_ = renderVideo; audioEnabled_ = captureAudio;
    audio_.clear(); api_->run();
    // Serialization and normal calls retain accurate audio state: never set
    // libretro's fast-savestate or hard-disable-audio flags.
    videoEnabled_ = audioEnabled_ = true;
}
bool LibretroHost::rewindPreviewNeedsPair() const {
    const bool woven = loaded_ && (api_->rewind_video ? (api_->rewind_video(0) & 1u) != 0 : frame_.height() > 288);
    return woven || (linkPeer_ && linkPeer_->rewindPreviewNeedsPair());
}
bool LibretroHost::previewLoadedState() {
    // KRS stores the machine at a frame boundary, without a framebuffer.
    // Draw the first displayable frame silently, then put the machine, clock
    // and battery memory back at the loaded boundary before play or net sync.
    const auto boundary = captureRewindState();
    if (boundary.isEmpty()) return false;
    beginRewindPreview();
    runRewindPreviewFrame(true, rewindPreviewNeedsPair());
    const bool restored = restoreRewindState(boundary);
    endRewindPreview();
    return restored;
}
void LibretroHost::beginRewindPreview() {
    if (rewindPreviewDepth_++ == 0) {
        rewindPreviewBeforeScope_ = rewindPreview_;
        rewindPreview_ = true;
        if (loaded_ && api_->rewind_video) api_->rewind_video(1);
    }
    if (linkPeer_) { Activation scope(linkPeer_.get()); linkPeer_->beginRewindPreview(); }
}
void LibretroHost::endRewindPreview() {
    if (!rewindPreviewDepth_) return;
    if (linkPeer_) { Activation scope(linkPeer_.get()); linkPeer_->endRewindPreview(); }
    if (--rewindPreviewDepth_ == 0) {
        if (loaded_ && api_->rewind_video) api_->rewind_video(2);
        rewindPreview_ = rewindPreviewBeforeScope_;
    }
}
void LibretroHost::runRewindPreviewFrame(bool renderVideo, bool singleFieldFallback, bool publishVideo, bool captureAudio) {
    struct PreviewScope {
        bool& flag; bool previous;
        explicit PreviewScope(bool& value):flag(value),previous(value) {flag=true;}
        ~PreviewScope() {flag=previous;}
    } scope(rewindPreview_);
    if(linkPeer_) {
        PreviewScope peerScope(linkPeer_->rewindPreview_);
        runFrame(renderVideo,captureAudio);
    } else runFrame(renderVideo,captureAudio);
    if (renderVideo && publishVideo && loaded_) {
        if (api_->rewind_video) api_->rewind_video(singleFieldFallback ? 4 : 3);
        if (linkPeer_) {
            Activation peerScope(linkPeer_.get());
            if (linkPeer_->api_->rewind_video) linkPeer_->api_->rewind_video(singleFieldFallback ? 4 : 3);
        }
    }
}
void LibretroHost::reset() {
    finishDebugFrame();
    debugToolsBoundary(KR_TRACE_RESET);
    ++inspectionGeneration_;
    runClock_ = {};
    spriteOwnership_ = {};
    suspendDebugHooks();
    if (linkPeer_) resetLinkedPair();
    else if (loaded_) { clearCoreCheats(); api_->reset(); resetAchievementMemory(); applyCheats(); audio_.clear(); }
    restoreDebugHooks(false);
}
LibretroHost::DebugCapabilities LibretroHost::debugCapabilities() const {
    DebugCapabilities result;
    if (loaded_ && api_->debug_capabilities && api_->debug_masks) {
        uint32_t video = 0; uint64_t audio = 0;
        api_->debug_capabilities(&video,&audio);
        result.video = video; result.audio = audio;
        result.firecore = contentFirecore_ && api_->inspect_info && api_->inspect_read;
        if (hasCdHardware()) result.audio |= quint64(0x3ff) << 24;
        if (api_->paprium_active && api_->paprium_active()) result.audio |= quint64(1) << 37;
    }
    return result;
}
void LibretroHost::setDebugMasks(quint32 video, quint64 audio) {
    const auto available = debugCapabilities();
    debugVideoMask_ = video & available.video;
    debugAudioMask_ = audio & available.audio;
    if (loaded_ && api_->debug_masks) api_->debug_masks(debugVideoMask_,debugAudioMask_);
    if (linkPeer_) { Activation scope(linkPeer_.get()); linkPeer_->setDebugMasks(video,audio); }
}
void LibretroHost::setDebugAudioGain(unsigned channel, unsigned percent) {
    if (channel >= debugAudioGains_.size()) return;
    percent = std::min(percent,100u);
    if (debugAudioGains_[channel] != percent) {
        debugAudioGains_[channel] = quint8(percent);
        if (initialized_ && api_->debug_gain) api_->debug_gain(channel,percent);
    }
    if (linkPeer_) { Activation scope(linkPeer_.get()); linkPeer_->setDebugAudioGain(channel,percent); }
}
void LibretroHost::setDebugBackdrop(quint32 rgb) {
    debugBackdrop_ = rgb & 0xffffff;
    if (initialized_ && api_->debug_backdrop) api_->debug_backdrop(debugBackdrop_);
    if (linkPeer_) { Activation scope(linkPeer_.get()); linkPeer_->setDebugBackdrop(rgb); }
}
bool LibretroHost::smsPauseStateSupported() const {
    return loaded_ && api_->sms_pause_state_version && api_->sms_pause_state_version() >= 1;
}
bool LibretroHost::isGameGear() const {
    if (!loaded_ || !api_->system_hw) return false;
    const auto hardware=api_->system_hw();
    return hardware==0x40 || hardware==0x41;
}
bool LibretroHost::gameGearLcdEnabled() const {
    return isGameGear() && localGameGearLcd_;
}
bool LibretroHost::isMasterSystem() const {
    if(!loaded_)return false;
    if(api_->system_hw) {
        const auto system=api_->system_hw();
        return system==0x10 || system==0x20 || system==0x21;
    }
    return contentExtension_=="sms";
}
bool LibretroHost::hardReset(QString& error, bool applyPending) {
    finishDebugFrame();
    debugToolsBoundary(KR_TRACE_POWER);
    ++inspectionGeneration_;
    error.clear();
    if (!loaded_) { error = Localization::text(QStringLiteral("Нет загруженной игры.")); return false; }
    if (applyPending && !movieConfigurationActive_ && isCd() &&
        !checkSelectedCd32xRamCart(error)) return false;
    auto nextCdBios = cdBiosSelection_;
    if (applyPending && !movieConfigurationActive_ && !linkParent_)
        for (int i=0; i<3; ++i) nextCdBios[i] = SegaCdBios::selection(dataPath_,i+1);
    const int selectedMegaLdSide = isMegaLd() ? discIndex() : 0;
    std::array<QByteArray,2> peerBattery;
    if (linkPeer_) for (unsigned i=0;i<2;++i) {
        const auto size=linkPeer_->saveMemorySizes_[i];
        const auto* bytes=linkPeer_->api_->get_memory_data(i?RETRO_MEMORY_RTC:RETRO_MEMORY_SAVE_RAM);
        if (size && bytes && size<=size_t(maxStateSize)) peerBattery[i]=QByteArray(static_cast<const char*>(bytes),qsizetype(size));
    }
    stopLinkedPair();
    achievementHashCache_.clear();
    achievementConsoleCache_ = 0;
    if (megaLd_ && SegaLdBios::resolveInDirectory(dataFolder(QStringLiteral("bios")),megaLdRegion_,error).isEmpty()) return false;
    if (isCd() && !checkDiscBios(discs_[discIndex_],error,{},&nextCdBios)) return false;
    // The active attachment also covers CHD, whose 32X header is core-detected.
    // Recheck the required Sega CD BIOS before unloading for a power cycle.
    const bool mdHardware = api_->system_hw ? ((api_->system_hw() & 0x80u) != 0)
        : (contentExtension_ != "sms" && contentExtension_ != "gg" && contentExtension_ != "sg");
    const auto wantedOption = [this,applyPending](const char* key, bool preference) {
        if (!movieConfigurationActive_ && applyPending) return preference;
        const auto value = variables_.find(key);
        return value != variables_.end() && (value->second == "connected" || value->second == "sega/mega cd");
    };
    const bool targetCd = !contentFirecore_ && !contentMdp_ && wantedOption("genesis_plus_gx_add_on", cdMode_ == ExpansionMode::Connected);
    if (targetCd && mdHardware && !isCd() && !megaLd_) {
        if (content_.size() > 8 * 1024 * 1024) {
            error = Localization::text(QStringLiteral("Подключение Sega CD для этого картриджа не поддерживается: размер ROM больше 8 МиБ."));
            return false;
        }
        if (!checkDiscBios(DiscImage{}, error,{},&nextCdBios)) return false;
    }
    // Reuse the selected content already in memory: archives need no second
    // selection and moved/deleted ROM files do not affect a power cycle.
    if (!flushSaveRam(error)) return false;
    cdBiosSelection_ = nextCdBios;
    resetAchievementMemory();
    achievementDescriptorCount_ = 0;
    suspendDebugHooks();
    clearCoreCheats();
    api_->unload_game();
    batterySave_.clear();
    loaded_ = false;
    audio_.clear(); frame_ = QImage(); spriteOwnership_ = {}; buttons_.fill(0);
    if (!discs_.isEmpty()) setDiscIdentity();
    if (megaLd_) setMegaLdIdentity();
    prepareCoreContent();
    CoreFileSystem::clearError();
    contentInfo_.data = discs_.isEmpty() && !megaLd_ ? coreContent_.constData() : nullptr;
    contentInfo_.size = size_t(coreContent_.size());
    retro_game_info game{};
    game.path = encodedGamePath_.constData();
    game.data = discs_.isEmpty() && !megaLd_ ? coreContent_.constData() : nullptr;
    game.size = size_t(coreContent_.size());
    contentInfoActive_ = true;
    if (!applyPowerOnOptions(error,applyPending)) { contentInfoActive_ = false; return false; }
    const bool accepted = api_->load_game(&game);
    contentInfoActive_ = false;
    if (!accepted) {
        error = Localization::text(QStringLiteral("Genesis Plus GX не смог перезапустить ROM."));
        unload(); return false;
    }
    loaded_ = true;
    if (megaLd_ && selectedMegaLdSide != 0) {
        if (selectedMegaLdSide < 0 || unsigned(selectedMegaLdSide) >= megaLdSideCount() ||
            !api_->megald_select_side(unsigned(selectedMegaLdSide)) || discIndex() != selectedMegaLdSide) {
            error = Localization::text(QStringLiteral("Не удалось восстановить выбранную сторону MegaLD после перезапуска питания."));
            unload(); return false;
        }
    }
    if (!applyGameGearLcd(error) || !applyScreenBorders(error)) { unload(); return false; }
    snapshot32xBios();
    runClock_ = {};
    setDebugBackdrop(debugBackdrop_);
    refreshRecordingIdentity();
    if (!discs_.isEmpty() && !CoreFileSystem::lastError().isEmpty()) { error = CoreFileSystem::lastError(); unload(); return false; }
    if (!discs_.isEmpty() && !registerDiscs(error)) { unload(); return false; }
    saveRamWritable_ = false;
    api_->get_system_av_info(&av_);
    if (!validAvInfo(av_)) {
        error = Localization::text(QStringLiteral("Ядро вернуло некорректные параметры видео/звука."));
        unload(); return false;
    }
    applyControllerPorts(true);
    saveMemorySizes_[0] = isCd() || megaLd_ ? 0 : api_->get_memory_size(RETRO_MEMORY_SAVE_RAM);
    saveMemorySizes_[1] = isCd() || megaLd_ ? 0 : api_->get_memory_size(RETRO_MEMORY_RTC);
    QString saveError;
    saveRamWritable_ = restoreSaveRam(saveError);
    if (!saveRamWritable_ && message) message(saveError + Localization::text(QStringLiteral(" Автозапись отключена, чтобы не затереть существующий файл.")));
    applyCheats();
    if (linkRequested_ && !startLinkedPair(error)) { unload(); return false; }
    if (linkPeer_) for (unsigned i=0;i<2;++i) {
        if (!peerBattery[i].isEmpty() && size_t(peerBattery[i].size())==linkPeer_->saveMemorySizes_[i]) {
            void* bytes=linkPeer_->api_->get_memory_data(i?RETRO_MEMORY_RTC:RETRO_MEMORY_SAVE_RAM);
            if (bytes) std::memcpy(bytes,peerBattery[i].constData(),size_t(peerBattery[i].size()));
        }
    }
    restoreDebugHooks(true);
    return true;
}
bool LibretroHost::has32x() const { return loaded_ && api_->features && (api_->features() & 2u); }
Cheats::Platform LibretroHost::cheatPlatform() const {
    const bool x32 = has32x();
    if (isCd()) return x32 ? Cheats::Platform::Cd32x : Cheats::Platform::SegaCd;
    if (x32) return Cheats::Platform::Sega32x;
    return contentExtension_ == "sms" || contentExtension_ == "gg" || contentExtension_ == "sg"
        ? Cheats::Platform::MasterSystem : Cheats::Platform::MegaDrive;
}
bool LibretroHost::cheatsSupported() const {
    return loaded_ && api_->cheat_reset && api_->cheat_set &&
        (!(api_->features && (api_->features() & 2u)) || api_->invalidate_code);
}
bool LibretroHost::cheatMemory(QByteArray& memory, quint32& base, bool& bigEndian, QString& error,
                              quint32* watchDomain) const {
    error.clear();
    if (watchDomain) *watchDomain = 0;
    if (!cheatsSupported() || !api_->get_memory_data || !api_->get_memory_size) {
        error = Localization::text(QStringLiteral("Память игры недоступна для поиска.")); return false;
    }
    const auto* ram = static_cast<const char*>(api_->get_memory_data(RETRO_MEMORY_SYSTEM_RAM));
    const bool md = cheatPlatform() != Cheats::Platform::MasterSystem;
    const auto size = std::min<size_t>(api_->get_memory_size(RETRO_MEMORY_SYSTEM_RAM),md?65536:8192);
    if (!ram || !size) { error = Localization::text(QStringLiteral("Память игры недоступна для поиска.")); return false; }
    QByteArray snapshot(qsizetype(size),Qt::Uninitialized);
    for (size_t i=0; i<size; ++i) {
#if Q_BYTE_ORDER == Q_LITTLE_ENDIAN
        snapshot[qsizetype(i)] = ram[md ? i^1u : i];
#else
        snapshot[qsizetype(i)] = ram[i];
#endif
    }
    memory = std::move(snapshot); base = md?0xff0000u:0xc000u; bigEndian = md;
    if (watchDomain) {
        // Both regions expose libretro's system RAM in canonical guest order.
        // Ask for the catalog only and require it to cover the search range.
        DebugInspectionRequest request;
        request.parts = KR_INSPECT_MEMORY;
        request.length = 0;
        const auto inspection = inspect(request);
        const quint32 expected = md ? KR_MEM_RAM : KR_MEM_ZRAM;
        if (inspection.available()) {
            for (quint32 i = 0; i < inspection.info.domain_count; ++i) {
                const auto& domain = inspection.info.domains[i];
                if (domain.id == expected && domain.address_base == base &&
                    domain.size >= size && bool(domain.big_endian) == bigEndian) {
                    *watchDomain = domain.id;
                    break;
                }
            }
        }
    }
    return true;
}
QString LibretroHost::cheatSupportText() const {
    if (!loaded_) return Localization::text(QStringLiteral("Сначала откройте игру."));
    if (!cheatsSupported()) return Localization::text(QStringLiteral("Для читов требуется обновлённое ядро эмуляции."));
    return Cheats::supportText(cheatPlatform());
}
void LibretroHost::clearCoreCheats() {
    if (api_->cheat_reset) api_->cheat_reset();
    activeCheatCodes_.clear();
}
void LibretroHost::loadCheats() {
    clearCoreCheats();
    QString error;
    if (!cheats_.load(QDir(dataFolder(QStringLiteral("cheats"))).filePath(gameKey_ + ".json"),cheatPlatform(),error) && message)
        message(error);
    if (cheatsSupported()) applyCheats();
    else if (message && std::any_of(cheats_.entries().begin(),cheats_.entries().end(),
                                   [](const CheatEntry& entry) { return entry.enabled; }))
        message(cheatSupportText());
}
void LibretroHost::applyCheats() {
    if (!cheatsSupported()) return;
    QList<QByteArray> codes;
    QSet<QByteArray> seen;
    for (const auto& entry : cheats()) if (entry.enabled) {
        for (const auto& part : entry.code.split(QLatin1Char('+'))) {
            const auto code = part.toLatin1();
            if (!seen.contains(code)) { seen.insert(code); codes.append(code); }
        }
    }
    if (codes == activeCheatCodes_) return;
    clearCoreCheats();
    for (qsizetype i = 0; i < codes.size(); ++i) api_->cheat_set(unsigned(i),true,codes[i].constData());
    // GPX patches its own ROM copy; invalidate translated SH-2 instructions
    // after both enabling and disabling ROM patches on an active 32X.
    if (api_->invalidate_code) api_->invalidate_code();
    activeCheatCodes_ = std::move(codes);
    if (linkPeer_) { Activation scope(linkPeer_.get()); linkPeer_->movieCheats_=cheats(); linkPeer_->movieCheatsActive_=true; linkPeer_->applyCheats(); }
}
bool LibretroHost::setCheats(const CheatList& entries, QString& error, bool* activeChanged) {
    error.clear();
    if (activeChanged) *activeChanged = false;
    if (!cheatsSupported()) { error = cheatSupportText(); return false; }
    if (!cheats_.set(entries,error)) return false;
    movieCheatsActive_ = false; movieCheats_.clear();
    const auto previous = activeCheatCodes_;
    applyCheats();
    if (activeChanged) *activeChanged = previous != activeCheatCodes_;
    return true;
}
void LibretroHost::prepareCoreContent() {
    coreContent_ = content_;
    if (!discs_.isEmpty()) return;
    if (picoProfile_ || !autoFixChecksum_ || contentExtension_ == "sms" || contentExtension_ == "gg" || contentExtension_ == "sg") return;
    enum class Layout { Plain, Swapped, Smd };
    Layout layout = Layout::Plain;
    QByteArray normalized = content_;
    const auto segaHeader = [](const QByteArray& bytes) {
        return bytes.size() >= 512 && bytes.mid(0x100,4) == "SEGA";
    };
    if (!segaHeader(normalized)) {
        const bool swapped = normalized.mid(0x100,16) == "ESAGM GE ARDVI E" ||
                             normalized.mid(0x100,12) == "ESAGG NESESI";
        if (swapped && !(normalized.size() & 1)) {
            layout = Layout::Swapped;
            for (qsizetype i = 0; i < normalized.size(); i += 2) std::swap(normalized[i], normalized[i+1]);
        } else if (normalized.size() > 512 && ((normalized.size()/512) & 1) &&
                   !(normalized.size()%512) && !((normalized.size()-512)%0x4000)) {
            layout = Layout::Smd;
            normalized = content_.mid(512);
            for (qsizetype offset = 0; offset < normalized.size(); offset += 0x4000) {
                const auto block = normalized.mid(offset,0x4000);
                for (qsizetype i = 0; i < 0x2000; ++i) {
                    normalized[offset+2*i] = block[0x2000+i];
                    normalized[offset+2*i+1] = block[i];
                }
            }
        } else return;
    }
    // Ambiguous BIN and unsupported layouts remain untouched. Only a valid
    // MD header in the detected byte order authorizes the two-byte patch.
    if (!segaHeader(normalized) || (normalized.size() & 1)) return;
    quint16 checksum = 0;
    // Read through the const buffer: non-const QByteArray indexing detaches
    // the shared ROM and needlessly copies up to 128 MiB just to sum bytes.
    const auto* checksumBytes = reinterpret_cast<const quint8*>(normalized.constData());
    for (qsizetype i = 0x200; i < normalized.size(); i += 2)
        checksum = quint16(checksum + (quint16(checksumBytes[i]) << 8) + checksumBytes[i+1]);
    // Identification belongs to the core: a valid but nonstandard header checksum
    // can select cartridge protection, banking or backup hardware. Older cores
    // without this query keep the original header rather than lose that identity.
    if (!api_->preserve_header_checksum || api_->preserve_header_checksum(
            reinterpret_cast<const std::uint8_t*>(normalized.constData()),
            size_t(normalized.size()), checksum)) return;
    const auto sourceOffset = [layout](qsizetype offset) {
        if (layout == Layout::Swapped) return offset ^ 1;
        if (layout == Layout::Smd) return 512 + (offset/0x4000)*0x4000 +
            ((offset & 1) ? 0 : 0x2000) + (offset%0x4000)/2;
        return offset;
    };
    coreContent_[sourceOffset(0x18e)] = char(checksum >> 8);
    coreContent_[sourceOffset(0x18f)] = char(checksum);
}
bool LibretroHost::setAutoFixChecksum(bool enabled, QString& error) {
    error.clear(); autoFixChecksum_ = enabled; return true;
}
bool LibretroHost::setCoreOption(const QByteArray& key, const QByteArray& value, QString& error, bool* changed) {
    error.clear();
    if (changed) *changed = false;
    if (initialized_) {
        const auto choices = variableValues_.find(key);
        if (choices == variableValues_.end() || !choices->second.contains(value)) {
            error = Localization::text(QStringLiteral("Ядро не поддерживает выбранный параметр: %1")).arg(QString::fromUtf8(key));
            return false;
        }
    }
    if (linkPeer_) { Activation scope(linkPeer_.get()); if (!linkPeer_->setCoreOption(key,value,error,changed)) return false; }
    optionOverrides_[key] = value;
    if (variables_[key] != value) {
        variables_[key] = value;
        variablesUpdated_ = true;
        if (changed) *changed = true;
    }
    return true;
}
bool LibretroHost::setRegion(int region, QString& error, bool* changed) {
    if (changed) *changed = false;
    if (isCd()) {
        const int needed = region ? region : discs_[discIndex_].region;
        if (needed>=1 && needed<=3 && SegaCdBios::resolveInDirectory(dataFolder(QStringLiteral("bios")),needed,error,cdBiosSelection_[needed-1]).isEmpty()) return false;
    }
    static const std::array<QByteArray,4> values{"auto", "ntsc-j", "ntsc-u", "pal"};
    if (region < 0 || region >= int(values.size())) {
        error = Localization::text(QStringLiteral("Неверный регион.")); return false;
    }
    return setCoreOption("genesis_plus_gx_region_detect", values[size_t(region)], error, changed);
}
bool LibretroHost::setRemoveSpriteLimit(bool enabled, QString& error, bool* changed) {
    if (changed) *changed = false;
    return setCoreOption("genesis_plus_gx_no_sprite_limit", enabled ? "enabled" : "disabled", error, changed);
}
bool LibretroHost::setFastCdLoading(bool enabled, QString& error, bool* changed) {
    if (changed) *changed = false;
    // Keep the drive's sector/audio clock intact; GPX retains its minimum
    // BIOS handshake delay while omitting simulated mechanical seek time.
    return setCoreOption("genesis_plus_gx_cd_latency", enabled ? "disabled" : "enabled", error, changed);
}
bool LibretroHost::setAudioLowPass(bool enabled, QString& error) {
    if (!enabled && !variables_.count(audioFilterKey)) {
        error.clear();
        return true;
    }
    return setCoreOption(audioFilterKey, enabled ? "low-pass" : "disabled", error);
}
bool LibretroHost::applyGameGearLcd(QString& error, bool* changed) {
    return setCoreOption("genesis_plus_gx_lcd_filter", gameGearLcdEnabled() ? "enabled" : "disabled", error, changed);
}
bool LibretroHost::setGameGearLcd(bool enabled, QString& error, bool* changed) {
    if (changed) *changed=false;
    if (enabled) {
        bool filterChanged=false;
        if (!setBlarggFilter(0,error,&filterChanged)) return false;
        if (changed) *changed=filterChanged;
    }
    const bool previous=localGameGearLcd_;
    localGameGearLcd_=enabled;
    bool lcdChanged=false;
    if (!applyGameGearLcd(error,&lcdChanged)) { localGameGearLcd_=previous; return false; }
    if (changed) *changed|=lcdChanged;
    return true;
}
bool LibretroHost::screenBordersSupported() const {
    if (!loaded_ || contentFirecore_ || megaLd_ || !api_->system_hw || !api_->input_viewport)
        return false;
    const auto values = variableValues_.find(screenBordersKey);
    return mdControllerHardware(api_->system_hw()) &&
        values != variableValues_.end() && values->second.contains("full");
}
bool LibretroHost::applyScreenBorders(QString& error) {
    error.clear();
    return !variableValues_.count(screenBordersKey) ||
        setCoreOption(screenBordersKey, screenBordersEnabled() ? "full" : "disabled", error);
}
bool LibretroHost::setScreenBorders(bool enabled, QString& error) {
    const bool previous = localScreenBorders_;
    localScreenBorders_ = enabled;
    if (applyScreenBorders(error)) return true;
    localScreenBorders_ = previous;
    return false;
}
bool LibretroHost::setBlarggFilter(int filter, QString& error, bool* changed) {
    if (changed) *changed = false;
    static const std::array<QByteArray,5> values{"disabled", "monochrome", "composite", "svideo", "rgb"};
    if (filter < 0 || filter >= int(values.size())) {
        error = Localization::text(QStringLiteral("Неверный фильтр Blargg.")); return false;
    }
    if (!setCoreOption("genesis_plus_gx_blargg_ntsc_filter", values[size_t(filter)], error, changed)) return false;
    localBlarggFilter_ = values[size_t(filter)];
    if (filter) {
        bool lcdChanged=false;
        if (!setGameGearLcd(false,error,&lcdChanged)) return false;
        if (changed) *changed|=lcdChanged;
    }
    return true;
}

ConsoleProfile LibretroHost::controllerProfile() const {
    switch (achievementConsoleId()) {
    case RC_CONSOLE_MASTER_SYSTEM: return ConsoleProfile::MasterSystem;
    case RC_CONSOLE_GAME_GEAR:     return ConsoleProfile::GameGear;
    case RC_CONSOLE_SG1000:        return ConsoleProfile::SG1000;
    case RC_CONSOLE_PICO:          return ConsoleProfile::Pico;
    default:                       return ConsoleProfile::MegaDrive;
    }
}

InputDisplayState LibretroHost::inputDisplay(bool withButtons) const {
    InputDisplayState state;
    if (!loaded_) return state;
    const auto profile = controllerProfile();
    // The callback map already resolves port gaps, multitaps, the J-Cart
    // and a second chained Justifier into stable logical player numbers.
    for (const int player : callbackPlayers_) {
        if (player < 0 || !controllerConnected_[player]) continue;
        if ((profile == ConsoleProfile::GameGear || profile == ConsoleProfile::Pico) && player != 0) continue;
        auto& slot = state.players[player];
        const auto kind = controllerKind(unsigned(player));
        switch (kind) {
        case ControllerType::LightPhaser: slot.device = InputDisplayDevice::LightPhaser; break;
        case ControllerType::Menacer: slot.device = InputDisplayDevice::Menacer; break;
        case ControllerType::Justifier: slot.device = InputDisplayDevice::Justifier; break;
        case ControllerType::Mouse: slot.device = InputDisplayDevice::Mouse; break;
        case ControllerType::Paddle: slot.device = InputDisplayDevice::Paddle; break;
        case ControllerType::HeartBeat: {
            slot.device = InputDisplayDevice::HeartBeat;
            const auto data = api_->heartbeat ? api_->heartbeat() : 0u;
            slot.x = (data >> 8) & 255;
            slot.y = data & 255;
            break;
        }
        case ControllerType::SportsPad: slot.device = InputDisplayDevice::SportsPad; break;
        case ControllerType::Pad:
            if (profile == ConsoleProfile::MasterSystem) slot.device = InputDisplayDevice::MasterSystem;
            else if (profile == ConsoleProfile::GameGear) slot.device = InputDisplayDevice::GameGear;
            else if (profile == ConsoleProfile::SG1000) slot.device = InputDisplayDevice::SG1000;
            else if (profile == ConsoleProfile::Pico) slot.device = InputDisplayDevice::Pico;
            else slot.device = controllerSixButton_[player] ? InputDisplayDevice::MegaDrive6
                                                           : InputDisplayDevice::MegaDrive3;
            break;
        }
        if (!withButtons) continue;
        slot.buttons = quint16(buttons_[player]);
        if (profile == ConsoleProfile::Pico) slot.buttons = quint16((picoDisplayInput_[3] << 4) | ((picoDisplayInput_[2]&8)?1:0) | ((picoDisplayInput_[2]&1)?256:0));
        if (kind != ControllerType::Pad && unsigned(player) < gunAim_.size()) {
            const auto& aim = gunAim_[player];
            if (isLightgun(kind)) slot.offscreen = aim.offscreen;
            else if (kind == ControllerType::Paddle) slot.x = aim.x;
            else if (isRelativeController(kind)) {
                slot.x = (aim.x > 0) - (aim.x < 0);
                slot.y = (aim.y > 0) - (aim.y < 0);
            }
        }
    }
    if (linkPeer_) state.players[1] = linkPeer_->inputDisplay(withButtons).players[0];
    return state;
}

void LibretroHost::setButtons(unsigned port, unsigned mask) {
    if (linkPeer_ && port == 1) { Activation scope(linkPeer_.get()); linkPeer_->setButtons(0,mask); return; }
    if (port >= buttons_.size()) return;
    if (controllerKind(port) == ControllerType::Pad && !controllerSixButton_[port])
        mask &= ~((1u << 2) | (1u << 9) | (1u << 10) | (1u << 11)); // Mode/X/Y/Z.
    buttons_[port] = controllerConnected_[port] ? mask : 0u;
}
bool LibretroHost::controllerConnected(unsigned port) const {
    return port < controllerConnected_.size() && controllerConnected_[port];
}
bool LibretroHost::setControllerConnected(unsigned port, bool connected) {
    if (port >= controllerConnected_.size() || controllerConnected_[port] == connected) return false;
    controllerConnected_[port] = connected;
    buttons_[port] = 0;
    applyControllerPorts();
    return true;
}
bool LibretroHost::controllerSixButton(unsigned port) const {
    return port < controllerSixButton_.size() && controllerSixButton_[port];
}
bool LibretroHost::setControllerSixButton(unsigned port, bool sixButton) {
    if (linkPeer_ && port==1) { Activation scope(linkPeer_.get()); linkPeer_->setControllerSixButton(0,sixButton); }
    if (port >= controllerSixButton_.size() || controllerSixButton_[port] == sixButton) return false;
    controllerSixButton_[port] = sixButton;
    buttons_[port] = 0;
    applyControllerPorts();
    return true;
}
bool LibretroHost::setControllerKind(unsigned player, ControllerType type) {
    if (player >= controllerKinds_.size() || int(type) < 0 || int(type) > int(ControllerType::HeartBeat) ||
        (player != 0 && type == ControllerType::HeartBeat) ||
        (player == 0 && (type == ControllerType::Menacer || type == ControllerType::Justifier)) ||
        (player == 2 && type != ControllerType::Justifier && type != ControllerType::Pad) ||
        (player >= 3 && type != ControllerType::Pad) ||
        controllerKinds_[player] == type) return false;
    controllerKinds_[player] = type;
    buttons_[player] = 0; if (player < gunAim_.size()) gunAim_[player] = {};
    applyControllerPorts();
    return true;
}
void LibretroHost::setGunAim(unsigned player, int x, int y, bool offscreen) {
    if (player < gunAim_.size()) gunAim_[player] = {int16_t(std::clamp(x,-32767,32767)),
        int16_t(std::clamp(y,-32767,32767)),offscreen};
}
void LibretroHost::setPointer(unsigned player, int x, int y) {
    if (player < gunAim_.size()) gunAim_[player] = {int16_t(std::clamp(x,-32768,32767)),
        int16_t(std::clamp(y,-32768,32767)),false};
}
bool LibretroHost::hasJCart() const {
    return loaded_ && !linkRequested_ && api_->system_hw &&
        mdControllerHardware(api_->system_hw()) && api_->jcart && api_->jcart();
}
unsigned LibretroHost::jcartPlayerBase() const {
    const auto adapter = controllerAdapter();
    if (adapter != ControllerAdapter::None) return adapterPlayerCount(adapter);
    return controllerConnected_[1] && controllerConnected_[2] && controllerKinds_[1] == ControllerType::Justifier &&
        controllerKinds_[2] == ControllerType::Justifier ? 3 : 2;
}
ControllerType LibretroHost::controllerKind(unsigned player) const {
    if (player >= controllerKinds_.size()) return ControllerType::Pad;
    if (linkRequested_ || linkParent_ || controllerAdapter() != ControllerAdapter::None ||
        (hasJCart() && player >= jcartPlayerBase() && player < jcartPlayerBase()+2)) return ControllerType::Pad;
    if (!loaded_) return controllerKinds_[player];
    const unsigned hardware=api_->system_hw?api_->system_hw():0;
    const bool md=mdControllerHardware(hardware),sms=smsControllerHardware(hardware);
    if (player == 2) return md && controllerConnected_[1] && controllerConnected_[2] &&
        controllerKinds_[1] == ControllerType::Justifier && controllerKinds_[2] == ControllerType::Justifier
        ? ControllerType::Justifier : ControllerType::Pad;
    if (player >= 3) return ControllerType::Pad;
    const auto kind=controllerKinds_[player];
    if (md && !player && heartBeat_) return ControllerType::HeartBeat;
    if (md) return kind==ControllerType::Mouse ||
        (player==1 && (kind==ControllerType::Menacer || kind==ControllerType::Justifier))
        ? kind : ControllerType::Pad;
    if (sms) return kind==ControllerType::LightPhaser || kind==ControllerType::Paddle || kind==ControllerType::SportsPad
        ? kind : ControllerType::Pad;
    return ControllerType::Pad;
}
bool LibretroHost::hasHeartBeat() const { return loaded_ && heartBeat_; }
ControllerAdapter LibretroHost::controllerAdapter() const {
    if (hasHeartBeat()) return ControllerAdapter::None;
    if (linkRequested_ || linkParent_) return ControllerAdapter::None;
    if (!loaded_) return adapter_;
    if (hasJCart() && adapterPlayerCount(adapter_) + 2 > MaxControllerPlayers) return ControllerAdapter::None;
    const unsigned hardware=api_->system_hw?api_->system_hw():0;
    return (isMasterTap(adapter_) ? smsControllerHardware(hardware) : mdControllerHardware(hardware))
        ? adapter_ : ControllerAdapter::None;
}
unsigned LibretroHost::controllerPlayerCount() const {
    if(isPico())return 1;
    if (hasJCart()) return jcartPlayerBase()+2;
    const auto adapter = controllerAdapter();
    if (adapter != ControllerAdapter::None) return adapterPlayerCount(adapter);
    // The chained second Justifier is a third logical input, still on port B.
    if (!linkRequested_ && controllerConnected_[1] && controllerConnected_[2] &&
        controllerKinds_[1] == ControllerType::Justifier && controllerKinds_[2] == ControllerType::Justifier &&
        (!loaded_ || (api_->system_hw && mdControllerHardware(api_->system_hw())))) return 3;
    return 2;
}
bool LibretroHost::setControllerAdapter(ControllerAdapter adapter, QString& error) {
    error.clear();
    if (!validControllerAdapter(int(adapter))) return false;
    if (adapter != ControllerAdapter::None && (linkRequested_ || linkParent_)) {
        error = Localization::text(QStringLiteral("Мультиадаптер недоступен при включённом Link Cable.")); return false;
    }
    if (adapter_ == adapter) return true;
    adapter_ = adapter; buttons_.fill(0); applyControllerPorts(); return true;
}
void LibretroHost::applyControllerPorts(bool force) {
    if (!loaded_) return;
    const unsigned hardware=api_->system_hw?api_->system_hw():0;
    const bool sms=smsControllerHardware(hardware);
    const bool md=mdControllerHardware(hardware);
    if (api_->heartbeat_manual)
        api_->heartbeat_manual(md && !linkRequested_ && !linkParent_ && adapter_ == ControllerAdapter::None &&
                               !hasJCart() && controllerKinds_[0] == ControllerType::HeartBeat);
    heartBeat_ = md && api_->heartbeat && api_->heartbeat();
    auto pad = [&](unsigned owner) -> unsigned {
        return md ? ((controllerSixButton_[owner] || (!owner && heartBeat_)) ? RETRO_DEVICE_SUBCLASS(RETRO_DEVICE_JOYPAD, 1)
            : RETRO_DEVICE_SUBCLASS(RETRO_DEVICE_JOYPAD, 0)) : RETRO_DEVICE_JOYPAD;
    };
    if (isPico()) {
        callbackPlayers_.fill(-1);callbackPlayers_[0]=0;return;
    }
    if (linkRequested_ || linkParent_) {
        callbackPlayers_.fill(-1); callbackPlayers_[0] = 0;
        const std::array<unsigned,2> wanted{{pad(0),RETRO_DEVICE_NONE}};
        for (unsigned i=0;i<2;++i) if (force || controllerDevices_[i]!=wanted[i]) { api_->set_controller_port_device(i,wanted[i]); controllerDevices_[i]=wanted[i]; }
        return;
    }
    const auto adapter = controllerAdapter();
    const bool extended = hasJCart() || adapter != ControllerAdapter::None ||
        controllerKind(0) == ControllerType::Mouse || controllerKind(1) == ControllerType::Mouse ||
        controllerKind(0) == ControllerType::Paddle || controllerKind(1) == ControllerType::Paddle ||
        controllerKind(0) == ControllerType::SportsPad || controllerKind(1) == ControllerType::SportsPad;
    if (extended && api_->configure_controllers && api_->input_map) {
        unsigned connected=0, six=0, kinds=0;
        for(unsigned player=0;player<MaxControllerPlayers;++player) {
            if(controllerConnected_[player])connected|=1u<<player;
            if(controllerSixButton_[player] || (!player && heartBeat_))six|=1u<<player;
            auto kind=controllerKind(player);
            if (kind==ControllerType::HeartBeat) kind=ControllerType::Pad;
            if ((sms && (kind==ControllerType::Mouse || kind==ControllerType::Menacer || kind==ControllerType::Justifier)) ||
                (md && (kind==ControllerType::Paddle || kind==ControllerType::SportsPad || kind==ControllerType::LightPhaser))) kind=ControllerType::Pad;
            kinds|=unsigned(kind)<<(player*3);
        }
        bool configured=true;
        if(force || !appliedExtended_ || appliedAdapter_!=adapter || appliedConnected_!=connected || appliedSixButton_!=six || appliedKinds_!=kinds) {
            configured=api_->configure_controllers(unsigned(adapter),connected,six,kinds);
            if(configured) {
                appliedExtended_=true;appliedAdapter_=adapter;appliedConnected_=connected;appliedSixButton_=six;appliedKinds_=kinds;
                controllerDevices_.fill(~0u);
            }
        }
        if(configured) {
            const auto mapping=api_->input_map();
            for(unsigned callback=0;callback<MaxControllerPlayers;++callback) {
                const unsigned owner=(mapping>>(callback*4))&15;
                callbackPlayers_[callback]=owner<MaxControllerPlayers?int(owner):-1;
            }
            return;
        }
        // A rejected topology must not reuse the previous core callback map.
        force=true;
    }
    if(appliedExtended_){force=true;appliedExtended_=false;}
    if (adapter != ControllerAdapter::None && api_->multitap) {
        unsigned connected = 0, six = 0, callback = 0;
        callbackPlayers_.fill(-1);
        for (unsigned player = 0; player < adapterPlayerCount(adapter); ++player) {
            if (controllerConnected_[player]) {
                connected |= 1u << player;
                callbackPlayers_[callback++] = int(player);
            }
            if (controllerSixButton_[player]) six |= 1u << player;
        }
        if (force || appliedAdapter_ != adapter || appliedConnected_ != connected || appliedSixButton_ != six) {
            if (api_->multitap(unsigned(adapter), connected, six)) {
                appliedAdapter_ = adapter; appliedConnected_ = connected; appliedSixButton_ = six;
                controllerDevices_.fill(~0u);
            }
        }
        return;
    }
    if (appliedAdapter_ != ControllerAdapter::None) { force = true; appliedAdapter_ = ControllerAdapter::None; }
    std::array<unsigned,2> devices{{RETRO_DEVICE_NONE,RETRO_DEVICE_NONE}};
    callbackPlayers_.fill(-1);
    unsigned callback = 0;
    for (unsigned port=0;port<2;++port) if (controllerConnected_[port]) {
        const auto kind = controllerKind(port);
        if (md && port == 1 && (kind == ControllerType::Menacer || kind == ControllerType::Justifier)) {
            devices[port] = kind == ControllerType::Menacer
                ? RETRO_DEVICE_SUBCLASS(RETRO_DEVICE_LIGHTGUN, 1)
                : RETRO_DEVICE_SUBCLASS(RETRO_DEVICE_LIGHTGUN, 2);
            callbackPlayers_[callback++] = int(port);
            // The second Justifier is chained to the first on port B; port A
            // remains an independently configured pad, never a hidden device.
            if (kind == ControllerType::Justifier && controllerConnected_[2] &&
                controllerKinds_[2] == ControllerType::Justifier) callbackPlayers_[callback] = 2;
        } else {
            devices[port] = sms && kind == ControllerType::LightPhaser
                ? RETRO_DEVICE_SUBCLASS(RETRO_DEVICE_LIGHTGUN, 0) : pad(port);
            callbackPlayers_[callback++] = int(port);
        }
    }
    // With hardware port A empty, GPX numbers port B's pad as player zero.
    // Seed that pad subtype before restoring the empty A port; this happens
    // only when the topology/type changes, never on state restore or per frame.
    if (devices[0] == RETRO_DEVICE_NONE && (devices[1] & RETRO_DEVICE_MASK) == RETRO_DEVICE_JOYPAD &&
        (force || controllerDevices_ != devices)) {
        api_->set_controller_port_device(0,devices[1]);
        controllerDevices_[0] = ~0u;
    }
    for (unsigned port=0;port<2;++port) {
        // Unchanged topology must not reset the emulated gun/pad protocol.
        if (force || controllerDevices_[port] != devices[port]) {
            api_->set_controller_port_device(port,devices[port]);
            controllerDevices_[port] = devices[port];
        }
    }
}
void LibretroHost::restoreFramePreview(const QImage& frame, double aspect) {
    frame_ = frame;
    spriteOwnership_ = {};
    av_.geometry.aspect_ratio = float(aspect);
}
double LibretroHost::aspectRatio() const {
    if (linkPeer_ && linkPresentationRole_==2) return linkPeer_->aspectRatio();
    if (av_.geometry.aspect_ratio > 0) return av_.geometry.aspect_ratio;
    return av_.geometry.base_height ? double(av_.geometry.base_width) / av_.geometry.base_height : 4.0 / 3.0;
}
QSize LibretroHost::nativeVideoSize() const { return VideoFrameGeometry::nativeSize(frame()); }
QRectF LibretroHost::inputViewport() const {
    const auto* h = linkPeer_ && linkPresentationRole_ == 2 ? linkPeer_.get() : this;
    if (!screenBordersEnabled() || !h->loaded_ || !h->api_->input_viewport) return {};
    const QSize raster = nativeVideoSize();
    int x = 0, y = 0;
    unsigned width = 0, height = 0;
    if (!VideoFrameGeometry::validSize(raster) ||
        !h->api_->input_viewport(&x,&y,&width,&height) ||
        !width || !height || width > 4096 || height > 4096) return {};
    const QRectF pixels(x,y,width,height);
    if (!pixels.intersects(QRectF(0,0,raster.width(),raster.height()))) return {};
    return QRectF(double(x)/raster.width(), double(y)/raster.height(),
                 double(width)/raster.width(), double(height)/raster.height());
}
bool LibretroHost::setRecordingVideoEnabled(bool enabled) {
    if (enabled && !loaded_) return false;
    if (initialized_ && api_->recording_video && api_->recording_frame) {
        if (!api_->recording_video(enabled)) return false;
    } else if (enabled) {
        for (const char* key : {"genesis_plus_gx_blargg_ntsc_filter", "genesis_plus_gx_lcd_filter",
                                "genesis_plus_gx_gun_cursor"}) {
            const auto option = variables_.find(key);
            if (option != variables_.end() && option->second != "disabled") return false;
        }
    }
    if (linkPeer_) {
        Activation scope(linkPeer_.get());
        if (!linkPeer_->setRecordingVideoEnabled(enabled)) {
            if (enabled && !recordingVideoEnabled_ && api_->recording_video)
                api_->recording_video(false);
            return false;
        }
    }
    recordingVideoEnabled_ = enabled;
    return true;
}
QImage LibretroHost::recordingFrame() const {
    const auto* h = linkPeer_ && linkPresentationRole_ == 2 ? linkPeer_.get() : this;
    if (!h->loaded_ || !h->recordingVideoEnabled_) return {};
    if (!h->api_->recording_video || !h->api_->recording_frame) {
        // Older binaries can provide exact native pixels only with their core
        // filter disabled. Never reconstruct a raster from filtered samples.
        for (const char* key : {"genesis_plus_gx_blargg_ntsc_filter", "genesis_plus_gx_lcd_filter",
                                "genesis_plus_gx_gun_cursor"}) {
            const auto option = h->variables_.find(key);
            if (option != h->variables_.end() && option->second != "disabled") return {};
        }
        if (h->frame_.size() != VideoFrameGeometry::nativeSize(h->frame_)) return {};
        return h->frame_;
    }
    const void* data = nullptr;
    unsigned width = 0, height = 0, format = 0;
    size_t pitch = 0;
    if (!h->api_->recording_frame(&data,&width,&height,&pitch,&format) || !data ||
        !width || !height || width > 4096 || height > 4096) return {};
    QImage::Format imageFormat;
    size_t bytesPerPixel = 2;
    switch (format) {
    case RETRO_PIXEL_FORMAT_RGB565: imageFormat = QImage::Format_RGB16; break;
    case RETRO_PIXEL_FORMAT_0RGB1555: imageFormat = QImage::Format_RGB555; break;
    case RETRO_PIXEL_FORMAT_XRGB8888: imageFormat = QImage::Format_RGB32; bytesPerPixel = 4; break;
    default: return {};
    }
    if (pitch < width * bytesPerPixel || pitch > size_t(std::numeric_limits<qsizetype>::max())) return {};
    const QImage wrapped(static_cast<const uchar*>(data),int(width),int(height),qsizetype(pitch),imageFormat);
    // convertToFormat owns converted 16-bit pixels. A matching 32-bit format
    // needs an explicit copy because the core rewrites its buffer next frame.
    return imageFormat == QImage::Format_RGB32 ? wrapped.copy() : wrapped.convertToFormat(QImage::Format_RGB32);
}
QByteArray LibretroHost::netplayDigest() const {
    if (!loaded_) return {};
    QCryptographicHash hash(QCryptographicHash::Sha256);
    for (unsigned id : {RETRO_MEMORY_SYSTEM_RAM, RETRO_MEMORY_VIDEO_RAM, RETRO_MEMORY_SAVE_RAM, RETRO_MEMORY_RTC}) {
        // The core trims reported SRAM after its first frame; use the same
        // fixed allocation bounds as snapshots so restoring frame zero hashes identically.
        const auto size=id==RETRO_MEMORY_SAVE_RAM?saveMemorySizes_[0]:id==RETRO_MEMORY_RTC?saveMemorySizes_[1]:api_->get_memory_size(id);
        const auto* data=api_->get_memory_data(id);
        if (data && size && size<=64*1024*1024) hash.addData(QByteArrayView(static_cast<const char*>(data),qsizetype(size)));
    }
    if (api_->get_bram) for (unsigned i=0;i<2;++i) {
        const void* data=nullptr; size_t size=0; const char* path=nullptr;
        if (api_->get_bram(i,&data,&size,&path) && data && size<=1024*1024)
            hash.addData(QByteArrayView(static_cast<const char*>(data),qsizetype(size)));
    }
    if (linkPeer_) hash.addData(linkPeer_->netplayDigest());
    return hash.result();
}
QByteArray LibretroHost::unpackNetworkState(const QByteArray& packed) {
    if(packed.size()<5 || packed.size()>128*1024*1024)return {};
    const auto length=qFromBigEndian<quint32>(packed.constData());
    if(length<128||length>128*1024*1024)return {};
    return StateCompression::unpack(packed, 128*1024*1024);
}
QByteArray LibretroHost::serialize() const { return serializeCore(false); }
QByteArray LibretroHost::serializeCore(bool includeClock, qsizetype prefix, qsizetype suffix) const {
    if (!loaded_) return {};
    const qsizetype size = serializedSize();
    const qsizetype clockBytes = includeClock ? runClockBytes : 0;
    if (size <= 0 || size > maxStateSize - clockBytes - prefix - suffix) return {};
    const qsizetype total = prefix + size + clockBytes + suffix;
    QByteArray result;
    if (linkPeer_) {
        result = captureLinkedState();
        if (result.size() != size) return {};
        if (prefix) result.prepend(QByteArray(prefix, char(0)));
        result.resize(total);
    } else {
        // The core may leave padding unwritten. Keep it deterministic and
        // serialize straight into the final rewind envelope when present.
        result = QByteArray(total, char(0));
        if (!api_->serialize(result.data() + prefix, size_t(size))) return {};
    }
    if (includeClock) {
        char* tail = result.data() + prefix + size;
        std::memcpy(tail,runClockMagic,8);
        qToBigEndian(runClock_.frames,tail+8);
        qToBigEndian(runClock_.ticks,tail+16);
    }
    return result;
}
bool LibretroHost::unserialize(const QByteArray& state) {
    return restoreCore(state.constData(),state.size());
}
qsizetype LibretroHost::nativeStatePayloadSize(qsizetype bytes) const {
    const qsizetype current = serializedSize();
    if (current > 0 && (bytes == current || bytes == current + runClockBytes)) return current;
    // The previous 32X state did not store the two SH-2 cache tag/LRU arrays.
    // Its core decoder validates the old wire version and starts with empty tags.
    constexpr qsizetype cacheMetadataBytes = 2 * (256 * 4 + 64);
    if (current > cacheMetadataBytes && !linkPeer_ && api_->features && (api_->features() & 2u)) {
        const qsizetype legacy = current - cacheMetadataBytes;
        if (bytes == legacy || bytes == legacy + runClockBytes) return legacy;
    }
    return 0;
}
bool LibretroHost::restoreCore(const char* data, qsizetype size, bool transactional) {
    ++inspectionGeneration_;
    const auto nativeSize = nativeStatePayloadSize(size);
    if (!loaded_ || !nativeSize) return false;
    RunClock clock;
    if (size == nativeSize + runClockBytes) {
        const char* tail = data + nativeSize;
        if (std::memcmp(tail,runClockMagic,8)) return false;
        clock = {qFromBigEndian<quint64>(tail+8),qFromBigEndian<quint64>(tail+16)};
    } else if (size != nativeSize) return false;
    spriteOwnership_ = {};
    if (linkPeer_) {
        if (!restoreLinkedState(QByteArray::fromRawData(data,nativeSize),transactional)) return false;
    } else {
        if (!api_->unserialize(data,size_t(nativeSize))) return false;
        if (megaLd_ && api_->megald_sides && api_->megald_side && api_->megald_select_side && discIndex() < 0) return false;
        applyControllerPorts();
    }
    runClock_ = clock;
    if (!rewindPreview_) debugToolsBoundary(KR_TRACE_RESTORE);
    return true;
}
QString LibretroHost::statePath(int slot) const {
    return QDir(dataFolder(QStringLiteral("states"))).filePath(gameKey_ +
        (linkRequested_ ? QStringLiteral(".link") : QString()) + QStringLiteral(".slot%1.krs").arg(slot));
}
QString LibretroHost::saveReadPath(const QString& directory, const QString& suffix) const {
    const QString prefix = dataFolder(directory) + QLatin1Char('/');
    const QString linkSuffix=directory==QLatin1String("states")&&linkRequested_?QStringLiteral(".link"):QString();
    const QString preferred = prefix + gameKey_ + linkSuffix + suffix;
    const QFileInfo existing(preferred);
    // A present but invalid new file must be reported, never masked by a legacy
    // fallback. No legacy source file is renamed, overwritten or removed.
    return !existing.exists() && !existing.isSymLink() && !legacyGameKey_.isEmpty()
        ? prefix + legacyGameKey_ + linkSuffix + suffix : preferred;
}

QStringList LibretroHost::stateSlotPaths() const {
    QStringList paths;
    if(loaded_)for(int slot=0;slot<10;++slot)
        paths.push_back(saveReadPath(QStringLiteral("states"),QStringLiteral(".slot%1.krs").arg(slot)));
    return paths;
}
unsigned LibretroHost::occupiedStateSlots() const {
    unsigned mask = 0;
    if (loaded_) for (int slot = 0; slot < 10; ++slot)
        if (QFileInfo(saveReadPath(QStringLiteral("states"), QStringLiteral(".slot%1.krs").arg(slot))).isFile()) mask |= 1u << slot;
    return mask;
}
QByteArray LibretroHost::captureRewindState() const {
    if (!loaded_) return {};
    std::array<const void*,4> memory{
        api_->get_memory_data(RETRO_MEMORY_SAVE_RAM),api_->get_memory_data(RETRO_MEMORY_RTC),nullptr,nullptr};
    std::array<size_t,4> sizes{saveMemorySizes_[0],saveMemorySizes_[1],0,0};
    const auto getBram = api_->get_bram_raw ? api_->get_bram_raw : api_->get_bram;
    const bool cd = hasCdHardware();
    if (cd && getBram) for (unsigned i = 0; i < 2; ++i) {
        const char* ignoredPath = nullptr;
        if (!getBram(i,&memory[i+2],&sizes[i+2],&ignoredPath)) {
            memory[i+2] = nullptr; sizes[i+2] = 0;
        }
    }
    if (cd && api_->get_bram_raw && !sizes[2]) return {};
    qsizetype suffix = 0;
    for (unsigned i = 0; i < sizes.size(); ++i) {
        if (sizes[i] > size_t(maxStateSize) || (sizes[i] && !memory[i]) ||
            sizes[i] > size_t(maxStateSize-suffix)) return {};
        suffix += qsizetype(sizes[i]);
    }
    const bool bram = sizes[2] || sizes[3];
    const qsizetype header = bram ? 28 : 20;
    QByteArray result = serializeCore(true,header,suffix);
    if (result.isEmpty()) return {};
    const qsizetype coreBytes = result.size()-header-suffix;
    char* bytes = result.data();
    std::memcpy(bytes,bram ? "KRREW002" : "KRREW001",8);
    qToBigEndian(quint32(coreBytes),bytes+8);
    for (unsigned i = 0; i < (bram ? 4u : 2u); ++i)
        qToBigEndian(quint32(sizes[i]),bytes+12+4*i);
    char* target = bytes+header+coreBytes;
    for (unsigned i = 0; i < sizes.size(); ++i) if (sizes[i]) {
        std::memcpy(target,memory[i],sizes[i]); target += sizes[i];
    }
    return result;
}
bool LibretroHost::restoreRewindState(const QByteArray& state) {
    if (!loaded_ || state.size() < 20 || state.size() > maxStateSize) return false;
    const bool bram = state.startsWith("KRREW002");
    const qsizetype header = bram ? 28 : 20;
    if ((!bram && !state.startsWith("KRREW001")) || state.size() < header) return false;
    const auto coreSize = qFromBigEndian<quint32>(state.constData()+8);
    std::array<quint32,4> sizes{};
    quint64 total = quint64(header)+coreSize;
    for (unsigned i = 0; i < (bram ? 4u : 2u); ++i) {
        sizes[i] = qFromBigEndian<quint32>(state.constData()+12+4*i); total += sizes[i];
    }
    if (sizes[0] != saveMemorySizes_[0] || sizes[1] != saveMemorySizes_[1] || total != quint64(state.size())) return false;
    std::array<void*,4> memory{
        api_->get_memory_data(RETRO_MEMORY_SAVE_RAM),api_->get_memory_data(RETRO_MEMORY_RTC),nullptr,nullptr};
    const auto getBram = api_->get_bram_raw ? api_->get_bram_raw : api_->get_bram;
    if (bram) for (unsigned i = 0; i < 2; ++i) {
        const void* data = nullptr; size_t size = 0; const char* ignoredPath = nullptr;
        if (getBram) getBram(i,&data,&size,&ignoredPath);
        if (size != sizes[i+2] || (size && !data)) return false;
        memory[i+2] = const_cast<void*>(data);
    }
    for (unsigned i = 0; i < sizes.size(); ++i) if (sizes[i] && !memory[i]) return false;
    if (!restoreCore(state.constData()+header,coreSize)) return false;
    const char* source = state.constData()+header+coreSize;
    for (unsigned i = 0; i < sizes.size(); ++i) if (sizes[i]) {
        std::memcpy(memory[i],source,sizes[i]); source += sizes[i];
    }
    audio_.clear();
    return true;
}
QByteArray LibretroHost::captureMovieState(bool checksum) const {
    return captureMoviePayload(checksum,true);
}
QByteArray LibretroHost::captureMoviePayload(bool checksum, bool includeClock) const {
    const auto core = serializeCore(includeClock);
    if (core.isEmpty() || exactCoreHash_.size() != 32 || romHash_.size() != 32) return {};
    std::array<const void*,4> memory{};
    std::array<size_t,5> sizes{size_t(core.size()),saveMemorySizes_[0],saveMemorySizes_[1],0,0};
    memory[0] = api_->get_memory_data(RETRO_MEMORY_SAVE_RAM);
    memory[1] = api_->get_memory_data(RETRO_MEMORY_RTC);
    if ((sizes[1] && !memory[0]) || (sizes[2] && !memory[1])) return {};
    quint32 bramMask = 0;
    for (unsigned index = 0; index < 2; ++index) {
        const auto getBram = api_->get_bram_raw ? api_->get_bram_raw : api_->get_bram;
        if (!getBram) break;
        const void* data = nullptr; size_t size = 0; const char* path = nullptr;
        if (!getBram(index,&data,&size,&path)) continue;
        if (!data || !size || size > 1024 * 1024) return {};
        memory[index+2] = data; sizes[index+3] = size; bramMask |= 1u << index;
    }
    const bool cd = hasCdHardware();
    if (cd && !(bramMask & 1u)) return {};
    quint64 total = 128;
    for (size_t size : sizes) total += size;
    constexpr quint64 maxMovieStateSize = 128ull * 1024 * 1024;
    if (total > maxMovieStateSize) return {};
    QByteArray bytes("KRMOV002",8);
    bytes.reserve(qsizetype(total));
    bytes += romHash_;
    bytes += recordingCoreHash_;
    for (size_t size : sizes) {
        const quint32 encoded = qToBigEndian(quint32(size));
        bytes.append(reinterpret_cast<const char*>(&encoded),4);
    }
    const quint32 encodedMask = qToBigEndian(bramMask);
    bytes.append(reinterpret_cast<const char*>(&encodedMask),4);
    bytes.append(32,'\0'); // Filled after the payload is complete.
    bytes += core;
    for (unsigned index = 0; index < 4; ++index)
        if (sizes[index+1]) bytes.append(static_cast<const char*>(memory[index]),qsizetype(sizes[index+1]));
    if (checksum) {
        QCryptographicHash payloadHash(QCryptographicHash::Sha256);
        payloadHash.addData(QByteArrayView(bytes.constData()+128,bytes.size()-128));
        bytes.replace(96,32,payloadHash.result());
    }
    return bytes;
}
QByteArray LibretroHost::networkCompatibility() const {
    if (!loaded_ || !api_->network_state_abi) return {};
    const char* contract = api_->network_state_abi();
    if (!contract || !*contract) return {};
    return digest(QByteArrayLiteral("KegaRefusion-network-state:") + QByteArray(contract) +
        (linkPeer_ ? (isGameGear() ? QByteArrayLiteral(":gg-link-v2") : QByteArrayLiteral(":md-link-v1")) : QByteArray()) +
        (api_->get_bram_raw ? QByteArrayLiteral(":rewind-native-v1") : QByteArray()) +
        (hasHeartBeat() ? QByteArrayLiteral(":heartbeat-v1") : QByteArray()) +
        (isSC3000() ? QByteArrayLiteral(":sc3000-v1") : QByteArray()) +
        (isPico() ? ((picoProfile_ & (1u<<12)) ? QByteArrayLiteral(":pico-copera-v2") : QByteArrayLiteral(":pico-devices-v2-pcm-reset-v1")) : QByteArray()) +
        (contentFirecore_ ? (api_->set_firecore_dmc_pcm ? QByteArrayLiteral(":firecore-v4") : QByteArrayLiteral(":firecore-v3")) : QByteArray()));
}
QByteArray LibretroHost::captureNetworkState(bool checksum) const {
    const auto identity = networkCompatibility();
    if (identity.size() != 32) return {};
    // The network packet carries the clock in metadata so older peers can read the core state.
    auto state = captureMoviePayload(checksum,false);
    if (state.size() < 128 || !state.startsWith("KRMOV002")) return {};
    state.replace(40,32,identity);
    return state;
}
bool LibretroHost::restoreMovieState(const QByteArray& state, QString& error, bool trusted, bool* restoredClock) {
    error.clear();
    constexpr quint64 maxMovieStateSize = 128ull * 1024 * 1024;
    const bool legacy = state.startsWith("KRMOV001");
    if (!loaded_ || state.size() < 128 || quint64(state.size()) > maxMovieStateSize ||
        (!legacy && !state.startsWith("KRMOV002")) || state.mid(8,32) != romHash_) {
        error = Localization::text(QStringLiteral("Состояние записи относится к другой игре или имеет неизвестный формат.")); return false;
    }
    std::array<quint32,5> sizes{};
    quint64 total = 128;
    for (unsigned i = 0; i < sizes.size(); ++i) {
        sizes[i] = qFromBigEndian<quint32>(state.constData()+72+4*i);
        total += sizes[i];
    }
    const quint32 bramMask = qFromBigEndian<quint32>(state.constData()+92);
    const bool hashValid = trusted
        ? std::all_of(state.constData()+96,state.constData()+128,[](char byte) { return byte == 0; })
        : [&state] {
            QCryptographicHash hash(QCryptographicHash::Sha256);
            hash.addData(QByteArrayView(state.constData()+128,state.size()-128));
            return state.mid(96,32) == hash.result();
        }();
    if (total != quint64(state.size()) || bramMask > 3 ||
        !nativeStatePayloadSize(sizes[0]) || sizes[1] != saveMemorySizes_[0] ||
        sizes[2] != saveMemorySizes_[1] ||
        (bool(bramMask & 1u) != bool(sizes[3])) ||
        (bool(bramMask & 2u) != bool(sizes[4])) || !hashValid) {
        error = Localization::text(QStringLiteral("Состояние записи повреждено или несовместимо.")); return false;
    }
    std::array<void*,4> memory{};
    memory[0] = api_->get_memory_data(RETRO_MEMORY_SAVE_RAM);
    memory[1] = api_->get_memory_data(RETRO_MEMORY_RTC);
    if ((sizes[1] && !memory[0]) || (sizes[2] && !memory[1])) {
        error = Localization::text(QStringLiteral("Память сохранения записи недоступна.")); return false;
    }
    const bool cd = hasCdHardware();
    if (cd && !(bramMask & 1u)) {
        error = Localization::text(QStringLiteral("В состоянии записи отсутствует BRAM Sega CD.")); return false;
    }
    for (unsigned index = 0; index < 2; ++index) {
        const void* data = nullptr; size_t size = 0; const char* path = nullptr;
        const auto getBram = api_->get_bram_raw ? api_->get_bram_raw : api_->get_bram;
        const bool present = getBram && getBram(index,&data,&size,&path);
        if (present != bool(bramMask & (1u << index)) ||
            (present && (!data || size != sizes[index+3]))) {
            error = Localization::text(QStringLiteral("BRAM записи несовместима с текущим ядром.")); return false;
        }
        memory[index+2] = const_cast<void*>(data);
    }
    const auto previous = serializeCore(true);
    if (previous.isEmpty()) { error = Localization::text(QStringLiteral("Не удалось сохранить текущее состояние перед загрузкой записи.")); return false; }
    spriteOwnership_ = {};
    if (!restoreCore(state.constData()+128,sizes[0],false)) {
        if (!unserialize(previous)) error = Localization::text(QStringLiteral("Ядро отклонило состояние записи; восстановить прежнее состояние не удалось."));
        else error = Localization::text(QStringLiteral("Ядро отклонило состояние записи."));
        return false;
    }
    // Native deserialization may rebuild memory regions; never use pointers
    // obtained before it. A failed postcheck leaves battery bytes untouched.
    memory[0] = api_->get_memory_data(RETRO_MEMORY_SAVE_RAM);
    memory[1] = api_->get_memory_data(RETRO_MEMORY_RTC);
    bool memoryValid = (!sizes[1] || memory[0]) && (!sizes[2] || memory[1]);
    for (unsigned index = 0; index < 2; ++index) {
        const void* data = nullptr; size_t size = 0; const char* path = nullptr;
        const auto getBram = api_->get_bram_raw ? api_->get_bram_raw : api_->get_bram;
        const bool present = getBram && getBram(index,&data,&size,&path);
        memoryValid &= present == bool(bramMask & (1u << index)) &&
            (!present || (data && size == sizes[index+3]));
        memory[index+2] = const_cast<void*>(data);
    }
    if (!memoryValid) {
        if (!unserialize(previous)) error = Localization::text(QStringLiteral("Память записи изменилась; восстановить прежнее состояние не удалось."));
        else error = Localization::text(QStringLiteral("Память записи изменилась при загрузке состояния."));
        return false;
    }
    qsizetype offset = 128 + sizes[0];
    for (unsigned index = 0; index < 4; ++index) {
        if (sizes[index+1]) std::memcpy(memory[index],state.constData()+offset,sizes[index+1]);
        offset += sizes[index+1];
    }
    if (restoredClock) *restoredClock = sizes[0] == nativeStatePayloadSize(sizes[0]) + runClockBytes;
    audio_.clear();
    return true;
}
void LibretroHost::refreshRecordingIdentity() {
    recordingAbi_.clear();
    if (api_->recording_abi) {
        const char* abi = api_->recording_abi();
        if (abi) recordingAbi_ = QByteArray(abi);
    }
    // Removing the loader workaround changes execution only for an active CD32X
    // RAM cartridge. Warn on older recordings without invalidating native states.
    if (!recordingAbi_.isEmpty() && isCd() && api_->features && (api_->features() & 2u)) {
        const auto cart = variables_.find(cd32xRamCartKey);
        if (cart != variables_.end() && (cart->second == "4" || cart->second == "8" || cart->second == "16"))
            recordingAbi_ += "-cd32x-ram-strict-address-v1";
    }
    if (!recordingAbi_.isEmpty() && api_->features && (api_->features() & 2u))
        recordingAbi_ += "-sh2-cache-v1";
    // Native serialization is platform/architecture dependent. The core's explicit
    // contract covers both the state layout and deterministic execution behavior.
    if (contentFirecore_ && !recordingAbi_.isEmpty()) recordingAbi_ += "-firecore-v3";
    if (linkRequested_ && !recordingAbi_.isEmpty()) recordingAbi_ += isGameGear() ? "-gg-link-v2" : "-md-link-v1";
    recordingCoreHash_ = recordingAbi_.isEmpty() ? exactCoreHash_
        : digest(QByteArrayLiteral("KegaRefusion-recording-contract:") + recordingAbi_ + ':'
                 + QSysInfo::kernelType().toUtf8() + ':' + QSysInfo::buildAbi().toUtf8());
}
QByteArray LibretroHost::movieCoreIdentity() const { return loaded_ ? recordingCoreHash_ : QByteArray(); }

void LibretroHost::resetAchievementMemory() {
    if (achievementMemoryInitialized_)
        rc_libretro_memory_destroy(&achievementMemory_);
    achievementMemoryInitialized_ = false;
    achievementMemoryConsole_ = 0;
}
void LibretroHost::achievementCoreMemoryInfo(uint32_t id, rc_libretro_core_memory_info_t* info) {
    if (!info) return;
    info->data = nullptr;
    info->size = 0;
    auto* host = active_;
    if (!host || !host->loaded_ || !host->api_->get_memory_data || !host->api_->get_memory_size) return;
    info->data = static_cast<uint8_t*>(host->api_->get_memory_data(id));
    if (!info->data) return;
    info->size = id == RETRO_MEMORY_SAVE_RAM && host->saveMemorySizes_[0]
        ? host->saveMemorySizes_[0] : host->api_->get_memory_size(id);
}
unsigned LibretroHost::achievementConsoleId() const {
    if (!loaded_ || megaLd_) return 0;
    if (achievementConsoleCache_) return achievementConsoleCache_;
    unsigned id = 0;
    if (isCd()) id = RC_CONSOLE_SEGA_CD;
    else if (contentNeeds32x_) id = RC_CONSOLE_SEGA_32X;
    else if (api_->system_hw) {
        switch (api_->system_hw()) {
        case 0x01: case 0x02: case 0x03: id = RC_CONSOLE_SG1000; break;
        case 0x10: case 0x20: case 0x21: id = RC_CONSOLE_MASTER_SYSTEM; break;
        case 0x40: case 0x41: id = RC_CONSOLE_GAME_GEAR; break;
        case 0x82: id = RC_CONSOLE_PICO; break;
        case 0x80: case 0x81: id = RC_CONSOLE_MEGA_DRIVE; break;
        case 0x84: id = content_.isEmpty() ? RC_CONSOLE_SEGA_CD : RC_CONSOLE_MEGA_DRIVE; break;
        default: break;
        }
    } else if (contentExtension_ == "sms") id = RC_CONSOLE_MASTER_SYSTEM;
    else if (contentExtension_ == "gg") id = RC_CONSOLE_GAME_GEAR;
    else if (contentExtension_ == "sg") id = RC_CONSOLE_SG1000;
    else id = RC_CONSOLE_MEGA_DRIVE;
    achievementConsoleCache_ = id;
    return id;
}
void* LibretroHost::achievementCdOpenTrack(const char*, uint32_t track) {
    auto* host = active_;
    return host && track == 1 && host->achievementCdHeader_.size() == 512
        ? host->achievementCdHeader_.data() : nullptr;
}
size_t LibretroHost::achievementCdReadSector(void* track, uint32_t sector, void* buffer, size_t count) {
    if (!track || !buffer || sector != 0 || count > 512) return 0;
    std::memcpy(buffer, track, count);
    return count;
}
void LibretroHost::achievementCdCloseTrack(void*) {}
uint32_t LibretroHost::achievementCdFirstSector(void*) { return 0; }
QString LibretroHost::achievementHash(QString& error) const {
    error.clear();
    if (!loaded_) { error = Localization::text(QStringLiteral("Нет загруженной игры.")); return {}; }
    if (megaLd_) { error = Localization::text(QStringLiteral("Достижения для MegaLD пока не поддерживаются.")); return {}; }
    if (!achievementHashCache_.isEmpty()) return achievementHashCache_;
    const unsigned console = achievementConsoleId();
    if (!console) { error = Localization::text(QStringLiteral("Не удалось определить систему для достижений.")); return {}; }
    const QByteArray path = isCd() ? QDir::toNativeSeparators(discs_[discIndex_].path).toUtf8()
        : (archiveMember_.isEmpty() ? contentName_.toUtf8() : archiveMember_);
    rc_hash_iterator_t iterator{};
    rc_hash_initialize_iterator(&iterator, path.constData(),
        isCd() ? nullptr : reinterpret_cast<const uint8_t*>(content_.constData()),
        isCd() ? 0 : size_t(content_.size()));
    if (isCd() && api_->get_cd_header) {
        achievementCdHeader_.resize(512);
        if (!api_->get_cd_header(achievementCdHeader_.data(), 512)) {
            achievementCdHeader_.clear();
            rc_hash_destroy_iterator(&iterator);
            error = Localization::text(QStringLiteral("Ядро не предоставило заголовок текущего диска."));
            return {};
        }
        iterator.callbacks.cdreader.open_track_iterator = nullptr;
        iterator.callbacks.cdreader.open_track = achievementCdOpenTrack;
        iterator.callbacks.cdreader.read_sector = achievementCdReadSector;
        iterator.callbacks.cdreader.close_track = achievementCdCloseTrack;
        iterator.callbacks.cdreader.first_track_sector = achievementCdFirstSector;
    } else if (isCd() && QFileInfo(discs_[discIndex_].path).suffix().compare("chd", Qt::CaseInsensitive) == 0) {
        rc_hash_destroy_iterator(&iterator);
        error = Localization::text(QStringLiteral("Для достижений CHD требуется ядро с доступом к заголовку диска."));
        return {};
    }
    char hash[33]{};
    const bool success = rc_hash_generate(hash, console, &iterator) != 0;
    rc_hash_destroy_iterator(&iterator);
    achievementCdHeader_.clear();
    if (!success) {
        error = Localization::text(QStringLiteral("Не удалось вычислить хеш RetroAchievements для этой игры."));
        return {};
    }
    achievementHashCache_ = QString::fromLatin1(hash);
    return achievementHashCache_;
}
bool LibretroHost::initializeAchievementMemory() {
    if (!loaded_) return false;
    const unsigned console = achievementConsoleId();
    if (!console) return false;
    if (!achievementMemoryInitialized_ || achievementMemoryConsole_ != console) {
        resetAchievementMemory();
        retro_memory_map map{};
        map.descriptors = achievementDescriptorCount_ ? achievementDescriptors_.data() : nullptr;
        map.num_descriptors = achievementDescriptorCount_;
        rc_libretro_memory_init(&achievementMemory_, &map, achievementCoreMemoryInfo, console);
        achievementMemoryInitialized_ = true;
        achievementMemoryConsole_ = console;
    }
    return true;
}
uint32_t LibretroHost::readAchievementMemory(uint32_t address, uint8_t* buffer, uint32_t count) {
    if (linkPeer_ && linkPresentationRole_==2) { Activation scope(linkPeer_.get()); return linkPeer_->readAchievementMemory(address,buffer,count); }
    if (!buffer || !count || !initializeAchievementMemory()) return 0;
    return rc_libretro_memory_read(&achievementMemory_, address, buffer, count);
}
bool LibretroHost::captureAchievementMemory(QByteArray& output) {
    if (linkPeer_ && linkPresentationRole_==2) {
        Activation scope(linkPeer_.get());
        return linkPeer_->captureAchievementMemory(output);
    }
    if (!initializeAchievementMemory()) { output.clear(); return false; }
    const auto& regions = achievementMemory_;
    if (!regions.count || regions.count > RC_LIBRETRO_MAX_MEMORY_REGIONS) {
        output.clear(); return false;
    }
    uint32_t span = 0, payload = 0;
    bool hasMemory = false;
    for (uint32_t i = 0; i < regions.count; ++i) {
        if (!regions.size[i] || regions.size[i] > maxAchievementSnapshotBytes - span) {
            output.clear(); return false;
        }
        span += uint32_t(regions.size[i]);
        if (regions.data[i]) {
            hasMemory = true;
            if (regions.size[i] > maxAchievementSnapshotBytes - payload) {
                output.clear(); return false;
            }
            payload += uint32_t(regions.size[i]);
        }
    }
    if (!hasMemory) { output.clear(); return false; }
    const qsizetype payloadStart = achievementSnapshotHeaderSize +
        qsizetype(regions.count) * achievementSnapshotRegionSize;
    output.resize(payloadStart + payload);
    char* bytes = output.data();
    std::memcpy(bytes, achievementSnapshotMagic, 8);
    qToBigEndian(regions.count, bytes + 8);
    qToBigEndian(payload, bytes + 12);
    uint32_t offset = 0;
    for (uint32_t i = 0; i < regions.count; ++i) {
        const qsizetype descriptor = achievementSnapshotHeaderSize +
            qsizetype(i) * achievementSnapshotRegionSize;
        const uint32_t size = uint32_t(regions.size[i]);
        qToBigEndian(size, bytes + descriptor);
        qToBigEndian(regions.data[i] ? offset : nullAchievementSnapshotOffset, bytes + descriptor + 4);
        if (regions.data[i]) {
            std::memcpy(bytes + payloadStart + offset, regions.data[i], size);
            offset += size;
        }
    }
    return true;
}
uint32_t LibretroHost::readAchievementSnapshot(const QByteArray& snapshot, uint32_t address,
                                               uint8_t* buffer, uint32_t count) {
    if (!buffer || !count || snapshot.size() < achievementSnapshotHeaderSize ||
        std::memcmp(snapshot.constData(), achievementSnapshotMagic, 8)) return 0;
    const char* bytes = snapshot.constData();
    const uint32_t regions = qFromBigEndian<uint32_t>(bytes + 8);
    const uint32_t payload = qFromBigEndian<uint32_t>(bytes + 12);
    if (!regions || regions > RC_LIBRETRO_MAX_MEMORY_REGIONS ||
        payload > maxAchievementSnapshotBytes) return 0;
    const qsizetype payloadStart = achievementSnapshotHeaderSize +
        qsizetype(regions) * achievementSnapshotRegionSize;
    if (snapshot.size() != payloadStart + payload) return 0;
    uint32_t span = 0, expectedOffset = 0;
    for (uint32_t i = 0; i < regions; ++i) {
        const qsizetype descriptor = achievementSnapshotHeaderSize +
            qsizetype(i) * achievementSnapshotRegionSize;
        const uint32_t size = qFromBigEndian<uint32_t>(bytes + descriptor);
        const uint32_t offset = qFromBigEndian<uint32_t>(bytes + descriptor + 4);
        if (!size || size > maxAchievementSnapshotBytes - span) return 0;
        span += size;
        if (offset != nullAchievementSnapshotOffset) {
            if (offset != expectedOffset || size > payload - expectedOffset) return 0;
            expectedOffset += size;
        }
    }
    if (expectedOffset != payload) return 0;
    uint32_t read = 0;
    for (uint32_t i = 0; i < regions; ++i) {
        const qsizetype descriptor = achievementSnapshotHeaderSize +
            qsizetype(i) * achievementSnapshotRegionSize;
        const uint32_t size = qFromBigEndian<uint32_t>(bytes + descriptor);
        const uint32_t offset = qFromBigEndian<uint32_t>(bytes + descriptor + 4);
        if (address >= size) { address -= size; continue; }
        if (offset == nullAchievementSnapshotOffset) break;
        const uint32_t available = size - address;
        const uint32_t copied = std::min(available, count);
        std::memcpy(buffer, bytes + payloadStart + offset + address, copied);
        read += copied;
        if (copied == count) break;
        count -= copied;
        buffer += copied;
        address = 0;
    }
    return read;
}
QString LibretroHost::achievementHardcoreBlockReason() const {
    if (!loaded_) return Localization::text(QStringLiteral("Сначала откройте игру."));
    if (!activeCheatCodes_.isEmpty())
        return Localization::text(QStringLiteral("Отключите активные читы для хардкорных достижений."));
    if (discs_.isEmpty() && coreContent_ != content_)
        return Localization::text(QStringLiteral("Отключите исправление контрольной суммы ROM для хардкорных достижений."));
    const auto fastCd = variables_.find("genesis_plus_gx_cd_latency");
    if (isCd() && fastCd != variables_.end() && fastCd->second == "disabled")
        return Localization::text(QStringLiteral("Отключите быструю загрузку CD для хардкорных достижений."));
    const auto spriteLimit = variables_.find("genesis_plus_gx_no_sprite_limit");
    if (spriteLimit != variables_.end() && spriteLimit->second == "enabled")
        return Localization::text(QStringLiteral("Включите ограничение спрайтов для хардкорных достижений."));
    const auto* disallowed = rc_libretro_get_disallowed_settings("Genesis Plus GX");
    for (const auto& [key,value] : variables_) {
        if (disallowed && !rc_libretro_is_setting_allowed(disallowed, key.constData(), value.constData()))
            return Localization::text(QStringLiteral("Параметр ядра %1 = %2 несовместим с хардкорными достижениями."))
                .arg(QString::fromUtf8(key), QString::fromUtf8(value));
    }
    return {};
}

bool LibretroHost::acceptsLegacyMovieCore(const QByteArray& identity) const {
    if (identity == exactCoreHash_) return true;
    if (recordingAbi_ != "kegarefusion-recording-v1") return false;
    // Released 0.10.0 binaries used a build hash. These are the verified original
    // implementations of v1, not a blanket acceptance of arbitrary old cores.
#if defined(Q_OS_WIN) && defined(Q_PROCESSOR_X86_64)
    return identity == QByteArray::fromHex("454dc6e41f9c7ebd22bfc2fa082ac2013dcd46889bb82ff9ca3f4124f3026b0e");
#elif defined(Q_OS_LINUX) && defined(Q_PROCESSOR_X86_64)
    return identity == QByteArray::fromHex("83c593f3138f24439520fd91f7b9f1251b35cd0d63087cdc4f9dc9476e3b529a");
#else
    return false;
#endif
}
QByteArray LibretroHost::movieGameIdentity() const {
    if (!loaded_) return {};
    if (megaLd_) return megaLdMediaIdentity_;
    if (discs_.isEmpty()) return digest((contentFirecore_ ? QByteArrayLiteral("KRMOV-ATF1") : QByteArrayLiteral("KRMOV-CART1")) + content_);
    // CD identity samples each source file at both ends. This is bounded even
    // for multi-gigabyte CHDs; it is not a whole-disc cryptographic guarantee.
    QCryptographicHash hash(QCryptographicHash::Sha256);
    hash.addData(QByteArrayView("KRMOV-CD1", 9));
    auto addNumber = [&hash](quint64 number) {
        const quint64 encoded = qToBigEndian(number);
        hash.addData(QByteArrayView(reinterpret_cast<const char*>(&encoded), sizeof(encoded)));
    };
    addNumber(quint64(discs_.size()));
    for (const auto& disc : discs_) {
        addNumber(quint64(disc.files.size()));
        for (const auto& file : disc.files) {
            QFile source(file.path);
            if (!source.open(QIODevice::ReadOnly) || source.size() <= 0) return {};
            const auto size = source.size();
            addNumber(quint64(size));
            constexpr qint64 sample = 64 * 1024;
            const QByteArray first = source.read(std::min(size, sample));
            if (first.size() != std::min(size, sample)) return {};
            hash.addData(first);
            if (size > sample) {
                if (!source.seek(std::max(qint64(0), size - sample))) return {};
                const QByteArray last = source.read(sample);
                if (last.size() != sample) return {};
                hash.addData(last);
            }
        }
    }
    return hash.result();
}
void LibretroHost::snapshot32xBios() {
    // Mode 1 can be selected by the native cartridge database during load.
    if (hasCdHardware() && variables_.count(bootRomKey)) {
        variables_[bootRomKey] = "disabled";
        optionOverrides_[bootRomKey] = "disabled";
    }
    active32xBiosFingerprints_ = {};
    // Capture only the hardware the core actually attached. The files can be
    // imported or removed while the current boot remains in memory.
    if (!api_->features || !(api_->features() & 2u)) return;
    for (int i = 3; i < 6; ++i) {
        const auto name = QLatin1String(biosRoleNames[i]);
        active32xBiosFingerprints_.insert(name,biosFingerprint(dataFolder(QStringLiteral("bios")),name,!isCd()));
    }
}
QJsonObject LibretroHost::movieBiosFingerprints() const {
    QJsonObject result;
    if (megaLd_) {
        const auto name = QLatin1String(biosRoleNames[megaLdRegion_+5]);
        result.insert(name,biosFingerprint(dataFolder(QStringLiteral("bios")),name,false,cdBiosSelection_));
    }
    if (hasCdHardware() && !megaLd_) for (int i = 0; i < 3; ++i) {
        const auto name = QLatin1String(biosRoleNames[i]);
        result.insert(name,biosFingerprint(dataFolder(QStringLiteral("bios")),name,false,cdBiosSelection_));
    }
    const auto boot = variables_.find(bootRomKey);
    if (boot != variables_.end() && boot->second == "enabled" && !hasCdHardware() && active32xBiosFingerprints_.isEmpty())
        result.insert(QLatin1String(MegaDriveBios::fileName), QString::fromLatin1(MegaDriveBios::sha256));
    for (auto it = active32xBiosFingerprints_.begin(); it != active32xBiosFingerprints_.end(); ++it)
        result.insert(it.key(),it.value());
    return result;
}
QJsonObject LibretroHost::movieConfiguration(bool forPowerReset) const {
    if (!loaded_) return {};
    const auto game = movieGameIdentity();
    if (game.size() != 32 || exactCoreHash_.size() != 32) return {};
    QJsonObject options;
    for (const auto& [key,value] : variables_)
        if (key != cd32xRamCartKey) options.insert(QString::fromUtf8(key), QString::fromUtf8(value));
    if (isCd() && api_->features && (api_->features() & 2u)) {
        const auto cart = variables_.find(cd32xRamCartKey);
        const QByteArray value = forPowerReset && !movieConfigurationActive_
            ? QByteArray(cd32xRamCartOption(cd32xRamCart_))
            : (cart == variables_.end() ? QByteArrayLiteral("disabled") : cart->second);
        if (value != "disabled") options.insert(QLatin1String(cd32xRamCartKey), QString::fromLatin1(value));
    }
    const bool dmcPcm = forPowerReset && !movieConfigurationActive_ ? firecoreDmcPcm_ : activeFirecoreDmcPcm_;
    if (contentFirecore_ && dmcPcm)
        options.insert(QLatin1String(dmcPcmKey), QStringLiteral("enabled"));
    auto bios = movieBiosFingerprints();
    if (forPowerReset && !movieConfigurationActive_) {
        if (!contentFirecore_ && !picoProfile_ && api_->system_hw && api_->system_hw() == 0x80 &&
            !hasCdHardware() && active32xBiosFingerprints_.isEmpty() && !contentNeeds32x_ && variables_.count(bootRomKey)) {
            const auto image = MegaDriveBios::find(dataFolder(QStringLiteral("bios")), MegaDriveBios::selection(dataPath_));
            const bool enabled = !image.bytes.isEmpty();
            options.insert(QLatin1String(bootRomKey), enabled ? QStringLiteral("enabled") : QStringLiteral("disabled"));
            const auto name = QLatin1String(MegaDriveBios::fileName);
            if (enabled) bios.insert(name, QString::fromLatin1(MegaDriveBios::sha256));
            else bios.remove(name);
        }
        options.insert(QString::fromLatin1(ym2612Key), QString::fromLatin1(ym2612Model(nukedYm2612_)));
        options.insert(QStringLiteral("genesis_plus_gx_ym2413"), smsFmEnabled_ ? QStringLiteral("enabled") : QStringLiteral("disabled"));
    }
    QJsonArray controllers;
    for (size_t i = 0; i < controllerKinds_.size(); ++i)
        controllers.append(QJsonObject{{QStringLiteral("connected"), controllerConnected_[i]},
            {QStringLiteral("sixButton"), controllerSixButton_[i]},
            {QStringLiteral("kind"), int(controllerKind(unsigned(i)))}});
    QJsonArray cheatsJson;
    for (const auto& entry : cheats())
        cheatsJson.append(QJsonObject{{QStringLiteral("code"),entry.code},
            {QStringLiteral("description"),entry.description},{QStringLiteral("enabled"),entry.enabled}});
    auto configuration = QJsonObject{{QStringLiteral("version"),2},
        {QStringLiteral("linkCable"),linkRequested_},
        {QStringLiteral("gameIdentity"),QString::fromLatin1(game.toHex())},
        {QStringLiteral("coreIdentity"),QString::fromLatin1(recordingCoreHash_.toHex())},
        {QStringLiteral("coreBuild"),QString::fromLatin1(exactCoreHash_.toHex())},
        {QStringLiteral("coreVersion"),QStringLiteral(KEGA_VERSION)},
        {QStringLiteral("emulatorVersion"),QStringLiteral(KEGA_VERSION)},
        {QStringLiteral("coreCompatibility"),QString::fromUtf8(recordingAbi_)},
        {QStringLiteral("options"),options},
        {QStringLiteral("autoFixChecksum"),autoFixChecksum_},
        {QStringLiteral("discIndex"),discIndex()},
        {QStringLiteral("frameRate"),fps()},
        {QStringLiteral("controllers"),controllers},
        {QStringLiteral("adapter"),int(controllerAdapter())},
        {QStringLiteral("jcart"),hasJCart()},
        {QStringLiteral("jcartBase"),hasJCart()?int(jcartPlayerBase()):0},
        {QStringLiteral("playerCount"),int(controllerPlayerCount())},
        {QStringLiteral("cheats"),cheatsJson},
        {QStringLiteral("bios"),bios}};
    if (isSC3000()) configuration.insert(QStringLiteral("scProfile"),int(scProfile_));
    if (isPico()) configuration.insert(QStringLiteral("picoProfile"),double(picoProfile_));
    if (contentFirecore_) configuration.insert(QStringLiteral("cartridgeProfile"),QStringLiteral("firecore"));
    return configuration;
}
bool LibretroHost::prepareNetwork(const QJsonObject& configuration,QString& error) {
    const auto localAdapter = adapter_;
    const bool preserveLocalAdapter = !movieConfigurationActive_;
    if (configuration.value(QStringLiteral("linkCable")).toBool(false)) adapter_ = ControllerAdapter::None;
    if (!setLinkCableEnabled(configuration.value(QStringLiteral("linkCable")).toBool(false),error)) { adapter_=localAdapter;return false; }
    const auto identity = networkCompatibility();
    if (identity.size() != 32 ||
        configuration.value(QStringLiteral("networkCompatibility")).toString() !=
            QString::fromLatin1(identity.toHex())) {
        error = Localization::text(QStringLiteral("Сетевые состояния ядер несовместимы."));
        adapter_ = localAdapter; applyControllerPorts();
        return false;
    }
    // The coordinator has matched the complete canonical media manifest. Safe
    // CUE downloads rename track paths, so recording filename identities differ.
    auto local = configuration;
    local.insert(QStringLiteral("gameIdentity"),QString::fromLatin1(movieGameIdentity().toHex()));
    local.insert(QStringLiteral("coreIdentity"),QString::fromLatin1(recordingCoreHash_.toHex()));
    const bool ok = prepareMovie(local,error);
    if (ok && preserveLocalAdapter) preMovieAdapter_ = localAdapter;
    else if (!ok) { adapter_ = localAdapter; applyControllerPorts(); }
    return ok;
}
bool LibretroHost::restoreNetworkState(const QByteArray& state,QString& error) {
    const auto identity = networkCompatibility();
    if (state.size() < 128 || !state.startsWith("KRMOV002") || identity.size() != 32 ||
        state.mid(40,32) != identity) {
        error = Localization::text(QStringLiteral("Сетевое состояние ядра несовместимо."));
        return false;
    }
    auto local = state;
    local.replace(8,32,romHash_);
    local.replace(40,32,recordingCoreHash_);
    return restoreMovieState(local,error);
}
bool LibretroHost::prepareMovie(const QJsonObject& configuration, QString& error) {
    error.clear();
    movieCompatibilityWarning_.clear();
    if (!loaded_) { error = Localization::text(QStringLiteral("Нет загруженной игры.")); return false; }
    const int version = configuration.value(QStringLiteral("version")).toInt(-1);
    if ((version != 1 && version != 2) ||
        !configuration.value(QStringLiteral("gameIdentity")).isString() ||
        !configuration.value(QStringLiteral("coreIdentity")).isString() ||
        !configuration.value(QStringLiteral("options")).isObject() ||
        !configuration.value(QStringLiteral("autoFixChecksum")).isBool() ||
        !configuration.value(QStringLiteral("discIndex")).isDouble() ||
        !configuration.value(QStringLiteral("controllers")).isArray() ||
        !configuration.value(QStringLiteral("cheats")).isArray() ||
        !configuration.value(QStringLiteral("bios")).isObject()) {
        error = Localization::text(QStringLiteral("Неверная конфигурация записи.")); return false;
    }
    if (configuration.contains(QStringLiteral("frameRate"))) {
        const auto rate = configuration.value(QStringLiteral("frameRate"));
        if (!rate.isDouble() || !std::isfinite(rate.toDouble()) || rate.toDouble() < 1 || rate.toDouble() > 240) {
            error = Localization::text(QStringLiteral("Неверная частота кадров записи.")); return false;
        }
    }
    const auto game = movieGameIdentity();
    const auto profileValue = configuration.value(QStringLiteral("cartridgeProfile"));
    const auto profile = profileValue.toString(QStringLiteral("md"));
    if ((!profileValue.isUndefined() && !profileValue.isString()) || profile != (contentFirecore_ ? QLatin1String("firecore") : QLatin1String("md")) ||
        game.isEmpty() || configuration.value(QStringLiteral("gameIdentity")).toString() != QString::fromLatin1(game.toHex())) {
        error = Localization::text(QStringLiteral("Запись относится к другой игре или изменённому образу диска.")); return false;
    }
    if(configuration.value(QStringLiteral("scProfile")).toInt(0)!=int(scProfile_)) {
        error=Localization::text(QStringLiteral("В записи используется другая конфигурация SC-3000."));return false;
    }
    if(configuration.contains(QStringLiteral("picoProfile"))) {
        const auto value=configuration.value(QStringLiteral("picoProfile"));
        if(!value.isDouble() || value.toDouble()!=double(picoProfile_)) {
            error=Localization::text(QStringLiteral("В записи используется другой набор устройств Pico."));return false;
        }
    }
    const auto identityText = configuration.value(QStringLiteral("coreIdentity")).toString().toLatin1();
    const auto identity = QByteArray::fromHex(identityText);
    if (identity.size() != 32 || identity.toHex() != identityText) {
        error = Localization::text(QStringLiteral("Повреждено описание версии ядра в записи.")); return false;
    }
    // Older recordings stored the emulator release under coreVersion, and the
    // earliest recordings had no release field at all.
    QString recordedVersion = configuration.value(QStringLiteral("emulatorVersion")).toString();
    if (recordedVersion.isEmpty())
        recordedVersion = configuration.value(QStringLiteral("coreVersion")).toString();
    const bool coreMismatch = version == 1 ? !acceptsLegacyMovieCore(identity) : identity != recordingCoreHash_;
    if (coreMismatch || (!recordedVersion.isEmpty() && recordedVersion != QStringLiteral(KEGA_VERSION))) {
        const auto requiredVersion = recordedVersion.isEmpty()
            ? (version == 1 ? QStringLiteral("0.10.0") : Localization::text(QStringLiteral("неизвестной версии")))
            : recordedVersion;
        const auto requiredBuild = configuration.value(QStringLiteral("coreBuild")).toString(
            QString::fromLatin1(identityText));
        movieCompatibilityWarning_ = Localization::text(QStringLiteral(
            "Запись: %1 / ядро %2\nСейчас: %3 / ядро %4\nВозможна рассинхронизация"))
            .arg(requiredVersion.left(40), requiredBuild.left(12),
                 QStringLiteral(KEGA_VERSION), QString::fromLatin1(exactCoreHash_.toHex().left(12)));
        // A compatibility mismatch is advisory. File bounds, game identity and
        // the core's own state decoder still determine whether loading is possible.
    }
    const auto recordedBios = configuration.value(QStringLiteral("bios")).toObject();
    QJsonObject installedBios;
    for (auto it = recordedBios.begin(); it != recordedBios.end(); ++it) {
        const auto value = biosFingerprint(dataFolder(QStringLiteral("bios")),it.key(),!isCd(),cdBiosSelection_);
        if (!value.isEmpty()) installedBios.insert(it.key(),value);
    }
    const bool tmss = configuration.value(QStringLiteral("options")).toObject()
        .value(QLatin1String(bootRomKey)).toString() == QLatin1String("enabled");
    if (recordedBios != installedBios || tmss != recordedBios.contains(QLatin1String(MegaDriveBios::fileName))) {
        error = Localization::text(QStringLiteral("BIOS записи отличаются от установленных.")); return false;
    }
    const int recordedDisc = configuration.value(QStringLiteral("discIndex")).toInt(-1);
    const int mediaCount = megaLd_ ? int(megaLdSideCount()) : int(discs_.size());
    if (recordedDisc < 0 || (mediaCount ? recordedDisc >= mediaCount : recordedDisc != 0)) {
        error = Localization::text(QStringLiteral("Номер диска записи не совпадает с плейлистом.")); return false;
    }
    if (!discs_.isEmpty()) {
        if (!DiscMedia::unchanged(discs_[recordedDisc],error)) return false;
        if (discs_[recordedDisc].needs32x && (!api_->features || !(api_->features() & 2u))) {
            error = Localization::text(QStringLiteral("Для выбранного диска записи требуется ядро CD32X.")); return false;
        }
    }
    const bool cd = hasCdHardware();
    if (cd && !api_->get_bram) {
        error = Localization::text(QStringLiteral("Для записи Sega CD требуется ядро с доступом к BRAM.")); return false;
    }
    auto options = configuration.value(QStringLiteral("options")).toObject();
    const auto dmcPcm = options.take(QLatin1String(dmcPcmKey));
    if (!dmcPcm.isUndefined() && (!contentFirecore_ || dmcPcm.toString() != QLatin1String("enabled"))) {
        error = Localization::text(QStringLiteral("Повреждено описание параметров ядра записи."));
        return false;
    }
    // Recordings made before this option always start without program RAM.
    // A requested cartridge must be supported before altering the live session.
    const auto ramCart = options.take(QLatin1String(cd32xRamCartKey));
    const QByteArray cartValue = ramCart.isUndefined() ? QByteArrayLiteral("disabled") : ramCart.toString().toUtf8();
    const auto supportedCart = variableValues_.find(cd32xRamCartKey);
    if (cartValue != "disabled" && (!isCd() || supportedCart == variableValues_.end() ||
        !supportedCart->second.contains(cartValue))) {
        error = Localization::text(QStringLiteral("Запись требует совместимое ОЗУ программ CD32X."));
        return false;
    }
    auto newOptions = variables_;
    if (newOptions.count(bootRomKey) && !tmss) newOptions[bootRomKey] = "disabled";
    const auto cart = newOptions.find(cd32xRamCartKey);
    if (cart != newOptions.end()) cart->second = cartValue;
    if (!options.contains(QStringLiteral("genesis_plus_gx_32x_add_on")) &&
        newOptions.count("genesis_plus_gx_32x_add_on"))
        newOptions["genesis_plus_gx_32x_add_on"] = "auto";
    bool changedOptions = options.size() + (cart != newOptions.end()) != qsizetype(variables_.size());
    for (auto entry = options.begin(); entry != options.end(); ++entry) {
        if (!entry.value().isString()) {
            error = Localization::text(QStringLiteral("Повреждено описание параметров ядра записи.")); return false;
        }
        const auto key = entry.key().toUtf8();
        const auto choices = variableValues_.find(key);
        const auto value = entry.value().toString().toUtf8();
        const auto current = newOptions.find(key);
        if (current == newOptions.end() || choices == variableValues_.end() || !choices->second.contains(value)) {
            changedOptions = true;
            continue;
        }
        current->second = value;
    }
    // Output processing is a local preference, independent of the recorded
    // hardware and of the remote host's output settings.
    if (const auto filter = variables_.find(audioFilterKey); filter != variables_.end())
        newOptions[audioFilterKey] = filter->second;
    newOptions["genesis_plus_gx_blargg_ntsc_filter"] = localBlarggFilter_;
    newOptions["genesis_plus_gx_lcd_filter"] = gameGearLcdEnabled() ? "enabled" : "disabled";
    if (const auto borders = newOptions.find(screenBordersKey); borders != newOptions.end())
        borders->second = screenBordersEnabled() ? "full" : "disabled";
    if (changedOptions) {
        if (!movieCompatibilityWarning_.isEmpty()) movieCompatibilityWarning_ += QLatin1Char('\n');
        movieCompatibilityWarning_ += Localization::text(QStringLiteral(
            "Набор параметров ядра изменился: недоступные параметры записи пропущены. Возможна рассинхронизация."));
    }
    const auto controllers = configuration.value(QStringLiteral("controllers")).toArray();
    if (controllers.size() != 3 && controllers.size() != int(MaxControllerPlayers)) { error = Localization::text(QStringLiteral("Неверная конфигурация контроллеров записи.")); return false; }
    const int adapterValue = configuration.value(QStringLiteral("adapter")).toInt(0);
    if (!validControllerAdapter(adapterValue) || (adapterValue && controllers.size() != int(MaxControllerPlayers)) ||
        (adapterValue && configuration.value(QStringLiteral("linkCable")).toBool())) {
        error = Localization::text(QStringLiteral("Неверная конфигурация контроллеров записи.")); return false;
    }
    std::array<bool,MaxControllerPlayers> connected{}, sixButton{};
    sixButton.fill(true);
    std::array<ControllerType,MaxControllerPlayers> kinds{};
    for (int i = 0; i < controllers.size(); ++i) {
        const auto value = controllers[i];
        const auto object = value.toObject();
        const auto kindValue = object.value(QStringLiteral("kind"));
        if (!value.isObject() || !object.value(QStringLiteral("connected")).isBool() ||
            !object.value(QStringLiteral("sixButton")).isBool() || !kindValue.isDouble() ||
            kindValue.toInt(-1) < 0 || kindValue.toInt(-1) > int(ControllerType::HeartBeat) ||
            (i == 0 && (kindValue.toInt() == int(ControllerType::Menacer) || kindValue.toInt() == int(ControllerType::Justifier))) ||
            (i == 2 && kindValue.toInt() != int(ControllerType::Pad) &&
             kindValue.toInt() != int(ControllerType::Justifier)) ||
            (i >= 3 && kindValue.toInt() != int(ControllerType::Pad))) {
            error = Localization::text(QStringLiteral("Неверная конфигурация контроллеров записи.")); return false;
        }
        connected[size_t(i)] = object.value(QStringLiteral("connected")).toBool();
        sixButton[size_t(i)] = object.value(QStringLiteral("sixButton")).toBool();
        kinds[size_t(i)] = ControllerType(kindValue.toInt());
    }
    // Older recordings have no topology metadata. New recordings and network
    // snapshots must match the loaded cartridge and its actual console ports.
    const bool topologyMetadata=configuration.contains(QStringLiteral("jcart")) ||
        configuration.contains(QStringLiteral("jcartBase"));
    if(!topologyMetadata && api_->jcart && api_->jcart()) {
        // Legacy recordings never described the cartridge sockets. Do not
        // reinterpret a saved third-gun or multitap preference as J-Cart input.
        const bool legacyChain=!adapterValue && connected[1] && connected[2] &&
            kinds[1]==ControllerType::Justifier && kinds[2]==ControllerType::Justifier;
        const unsigned base=adapterValue ? adapterPlayerCount(ControllerAdapter(adapterValue)) :
            legacyChain ? 3u : 2u;
        if(base+1<MaxControllerPlayers) {
            connected[base]=false;
            connected[base+1]=false;
        }
    }
    if(topologyMetadata) {
        const auto jcartValue=configuration.value(QStringLiteral("jcart"));
        const auto baseValue=configuration.value(QStringLiteral("jcartBase"));
        const auto countValue=configuration.value(QStringLiteral("playerCount"));
        const auto adapterField=configuration.value(QStringLiteral("adapter"));
        const auto linkValue=configuration.value(QStringLiteral("linkCable"));
        const bool linked=linkValue.toBool();
        const unsigned hardware=api_->system_hw?api_->system_hw():0;
        const bool md=mdControllerHardware(hardware),sms=smsControllerHardware(hardware);
        const bool actualJcart=!linked && api_->jcart && api_->jcart();
        const bool recordedJcart=jcartValue.toBool();
        const bool adapterSupported=adapterValue==0 ||
            (isMasterTap(ControllerAdapter(adapterValue)) ? sms : md);
        const bool chain=adapterValue==0 && md && connected[1] && connected[2] &&
            kinds[1]==ControllerType::Justifier && kinds[2]==ControllerType::Justifier;
        const int base=adapterValue ? int(adapterPlayerCount(ControllerAdapter(adapterValue))) :
            chain ? 3 : isPico() ? 1 : 2;
        const int count=linked ? 2 : base+(recordedJcart?2:0);
        bool valid=jcartValue.isBool() && baseValue.isDouble() && countValue.isDouble() &&
            adapterField.isDouble() && linkValue.isBool() && adapterSupported &&
            recordedJcart==actualJcart && baseValue.toInt(-1)==(recordedJcart?base:0) &&
            countValue.toInt(-1)==count && count<=int(MaxControllerPlayers);
        for(int player=0;valid && player<controllers.size();++player) {
            const auto kind=kinds[size_t(player)];
            if(adapterValue || linked || player>=count) valid=kind==ControllerType::Pad;
            else if(player==2 && chain) valid=kind==ControllerType::Justifier;
            else if(player>=2) valid=kind==ControllerType::Pad;
            else if(md) valid=kind==ControllerType::Pad || kind==ControllerType::Mouse ||
                (!player && kind==ControllerType::HeartBeat) ||
                (player==1 && (kind==ControllerType::Menacer || kind==ControllerType::Justifier));
            else if(sms) valid=kind==ControllerType::Pad || kind==ControllerType::LightPhaser ||
                kind==ControllerType::Paddle || kind==ControllerType::SportsPad;
            else valid=kind==ControllerType::Pad;
        }
        if(!valid) {
            error = Localization::text(QStringLiteral("Неверная конфигурация контроллеров записи."));
            return false;
        }
    }
    const auto cheatArray = configuration.value(QStringLiteral("cheats")).toArray();
    if (cheatArray.size() > Cheats::MaxEntries) { error = Localization::text(QStringLiteral("Слишком много читов в записи.")); return false; }
    CheatList decoded, normalized;
    for (const auto& value : cheatArray) {
        const auto object = value.toObject();
        if (!value.isObject() || !object.value(QStringLiteral("code")).isString() ||
            !object.value(QStringLiteral("description")).isString() ||
            !object.value(QStringLiteral("enabled")).isBool()) {
            error = Localization::text(QStringLiteral("Неверные читы записи.")); return false;
        }
        decoded.append({object.value(QStringLiteral("code")).toString(),
            object.value(QStringLiteral("description")).toString(),
            object.value(QStringLiteral("enabled")).toBool()});
    }
    if (!Cheats::normalize(decoded, cheatPlatform(), normalized, error)) return false;
    if (normalized != decoded || (!cheatsSupported() &&
        std::any_of(normalized.begin(),normalized.end(),[](const CheatEntry& entry) { return entry.enabled; }))) {
        error = Localization::text(QStringLiteral("Читы записи несовместимы с ядром.")); return false;
    }
    // Every validation above precedes changes to live emulation. Keep movie
    // cheats in memory so replay never rewrites the user's cheat file.
    if (!movieConfigurationActive_) {
        preMovieVariables_ = variables_;
        preMovieOptionOverrides_ = optionOverrides_;
        preMovieFirecoreDmcPcm_ = activeFirecoreDmcPcm_;
        preMovieAutoFixChecksum_ = autoFixChecksum_;
        preMovieControllerConnected_ = controllerConnected_;
        preMovieControllerSixButton_ = controllerSixButton_;
        preMovieControllerKinds_ = controllerKinds_;
        preMovieAdapter_ = adapter_;
        movieConfigurationActive_ = true;
    }
    linkRequested_ = configuration.value(QStringLiteral("linkCable")).toBool(false);
    activeFirecoreDmcPcm_ = !dmcPcm.isUndefined();
    optionOverrides_ = newOptions;
    for (const auto& [key,value] : newOptions) if (variables_[key] != value) {
        variables_[key] = value; variablesUpdated_ = true;
    }
    autoFixChecksum_ = configuration.value(QStringLiteral("autoFixChecksum")).toBool();
    controllerConnected_ = connected; controllerSixButton_ = sixButton; controllerKinds_ = kinds;
    adapter_ = ControllerAdapter(adapterValue);
    movieCheats_ = std::move(normalized); movieCheatsActive_ = true;
    buttons_.fill(0); gunAim_.fill(GunAim{});
    const int previousDisc = discIndex();
    if (megaLd_) {
        if (recordedDisc != previousDisc && !selectDisc(recordedDisc,error)) return false;
    } else if (recordedDisc != discIndex_) { discIndex_ = recordedDisc; setDiscIdentity(); }
    if (hardReset(error)) {
        // AUTO may resolve differently after a cartridge-region catalog update.
        // Native GPX states do not contain the console clock/PAL selection, so
        // replay must retain the cadence recorded alongside the snapshot.
        // Explicit region/VDP choices and unrelated hardware keep their policy.
        const unsigned hardware = api_->system_hw ? api_->system_hw() : 0;
        const double recordedRate = configuration.value(QStringLiteral("frameRate")).toDouble(0);
        const bool recordedPal = std::abs(recordedRate - 50.0) < 1.0;
        const bool recordedNtsc = std::abs(recordedRate - 60.0) < 1.0;
        const bool actualPal = std::abs(fps() - 50.0) < 1.0;
        const bool actualNtsc = std::abs(fps() - 60.0) < 1.0;
        if ((hardware == 0x20 || hardware == 0x21 || hardware == 0x80) &&
            options.value(QStringLiteral("genesis_plus_gx_region_detect")).toString() == QLatin1String("auto") &&
            options.value(QStringLiteral("genesis_plus_gx_vdp_mode")).toString() == QLatin1String("auto") &&
            ((recordedPal && actualNtsc) || (recordedNtsc && actualPal))) {
            const QByteArray region = recordedPal ? QByteArrayLiteral("pal") : QByteArrayLiteral("ntsc-u");
            variables_["genesis_plus_gx_region_detect"] = region;
            optionOverrides_["genesis_plus_gx_region_detect"] = region;
            variablesUpdated_ = true;
            if (!hardReset(error)) return false;
        }
        return true;
    }
    // Preflight failures leave the original core running; undo the pending
    // playlist selection so a caller can restore its previous movie state.
    if (loaded_ && previousDisc != discIndex()) {
        if (megaLd_) { QString ignored; selectDisc(previousDisc,ignored); }
        else { discIndex_ = previousDisc; setDiscIdentity(); }
    }
    return false;
}
bool LibretroHost::restoreMovieConfiguration(QString& error, bool keepRunningHardware) {
    error.clear();
    if (!movieConfigurationActive_) return true;
    // Ending/taking over a recording preserves the running FM and RAM cart.
    // Recovery and unload restore the original complete configuration.
    if (keepRunningHardware && loaded_) {
        for (const char* key : {ym2612Key, "genesis_plus_gx_ym2413", cd32xRamCartKey, bootRomKey}) {
            const auto current = variables_.find(key);
            if (current != variables_.end()) {
                preMovieVariables_[current->first] = current->second;
                preMovieOptionOverrides_[current->first] = current->second;
            }
        }
    }
    if (!keepRunningHardware || !loaded_) {
        activeFirecoreDmcPcm_ = preMovieFirecoreDmcPcm_;
        if (loaded_ && api_->set_firecore_dmc_pcm)
            api_->set_firecore_dmc_pcm(contentFirecore_ && activeFirecoreDmcPcm_);
    }
    if (const auto filter = variables_.find(audioFilterKey); filter != variables_.end()) {
        preMovieVariables_[audioFilterKey] = filter->second;
        preMovieOptionOverrides_[audioFilterKey] = filter->second;
    }
    preMovieVariables_["genesis_plus_gx_blargg_ntsc_filter"] = localBlarggFilter_;
    preMovieOptionOverrides_["genesis_plus_gx_blargg_ntsc_filter"] = localBlarggFilter_;
    preMovieVariables_["genesis_plus_gx_lcd_filter"] = gameGearLcdEnabled() ? "enabled" : "disabled";
    preMovieOptionOverrides_["genesis_plus_gx_lcd_filter"] = preMovieVariables_["genesis_plus_gx_lcd_filter"];
    if (const auto borders = preMovieVariables_.find(screenBordersKey); borders != preMovieVariables_.end()) {
        borders->second = screenBordersEnabled() ? "full" : "disabled";
        preMovieOptionOverrides_[screenBordersKey] = borders->second;
    }
    const bool optionChanged = variables_ != preMovieVariables_;
    variables_ = std::move(preMovieVariables_);
    optionOverrides_ = std::move(preMovieOptionOverrides_);
    variablesUpdated_ |= optionChanged;
    autoFixChecksum_ = preMovieAutoFixChecksum_;
    controllerConnected_ = preMovieControllerConnected_;
    controllerSixButton_ = preMovieControllerSixButton_;
    controllerKinds_ = preMovieControllerKinds_;
    adapter_ = preMovieAdapter_;
    movieCheats_.clear(); movieCheatsActive_ = false;
    movieConfigurationActive_ = false;
    buttons_.fill(0); gunAim_.fill(GunAim{});
    if (loaded_) {
        applyControllerPorts();
        applyCheats();
        if (!discs_.isEmpty()) setDiscIdentity();
    }
    return true;
}
QByteArray LibretroHost::stateCoreIdentity() const {
    if (contentFirecore_) return digest(coreHash_ + QByteArrayLiteral("kegarefusion-firecore-state-v1") +
        (linkPeer_ ? QByteArrayLiteral(":md-link-v1") : QByteArray()));
    if (linkPeer_) return digest(coreHash_ + (isGameGear() ? QByteArrayLiteral("gg-link-state-v1") : QByteArrayLiteral("md-link-state-v1")));
    // Ordinary MD/CD retain their stable GPX state identity. The attachment
    // has its own versioned state contract, independent of executable hashes.
    if (api_->paprium_cd_active && api_->paprium_cd_active())
        return digest(coreHash_ + QByteArrayLiteral("kegarefusion-gpx-f27655b-paprium-cd-v5"));
    if (api_->paprium_active && api_->paprium_active())
        return digest(coreHash_ + QByteArrayLiteral("kegarefusion-gpx-f27655b-paprium-v5"));
    if (megaLd_) return digest(coreHash_ + QByteArrayLiteral("kegarefusion-megald-state-v1"));
    if (!isCd() && hasCdHardware()) {
        const bool x32 = api_->features && (api_->features() & 2u);
        return digest(coreHash_ + QByteArrayLiteral("kegarefusion-cd-mode1-state-v1") + (x32 ? "32x" : "md"));
    }
    if (api_->features && (api_->features() & 2u))
        return digest(coreHash_ + QByteArrayLiteral("kegarefusion-32x-state-v1"));
    return coreHash_;
}
bool LibretroHost::saveState(int slot, QString& error) {
    if (!loaded_ || slot < 0 || slot > 9) { error = Localization::text(QStringLiteral("Нет игры или неверный слот сохранения.")); return false; }
    return saveStateFile(statePath(slot), error, true);
}
bool LibretroHost::saveStateToFile(const QString& path, QString& error) {
    return saveStateFile(path, error, false);
}
bool LibretroHost::saveStateFile(const QString& path, QString& error, bool keepPrevious) {
    if (!loaded_ || path.isEmpty()) { error = Localization::text(QStringLiteral("Нет игры или не выбран файл сохранения.")); return false; }
    if (isCd() && discEjected()) { error = Localization::text(QStringLiteral("Закройте привод перед сохранением состояния.")); return false; }
    QByteArray payload = serializeCore(true);
    if (payload.isEmpty()) { error = Localization::text(QStringLiteral("Ядро не смогло сохранить состояние.")); return false; }
    const QByteArray progress = captureAchievementProgress ? captureAchievementProgress() : QByteArray();
    if (progress.size() > maxAchievementProgressSize ||
        (!progress.isEmpty() && payload.size() > maxStateSize - 16 - progress.size())) {
        error = Localization::text(QStringLiteral("Прогресс достижений слишком велик для сохранения.")); return false;
    }
    if (!progress.isEmpty()) {
        QByteArray wrapped;
        wrapped.reserve(16 + payload.size() + progress.size());
        wrapped.append(achievementStateMagic);
        const quint32 nativeSize = qToBigEndian(quint32(payload.size()));
        const quint32 progressSize = qToBigEndian(quint32(progress.size()));
        wrapped.append(reinterpret_cast<const char*>(&nativeSize), sizeof(nativeSize));
        wrapped.append(reinterpret_cast<const char*>(&progressSize), sizeof(progressSize));
        wrapped.append(payload);
        wrapped.append(progress);
        payload = std::move(wrapped);
    }
    if (captureScriptData) {
        payload = ScriptStateEnvelope::wrap(payload, captureScriptData());
        if (payload.isEmpty()) {
            error = Localization::text(QStringLiteral("Неверный размер сохранения.")); return false;
        }
    }
    QByteArray bytes = stateMagic + romHash_ + stateCoreIdentity() + digest(payload);
    quint32 size = qToBigEndian(quint32(payload.size()));
    bytes.append(reinterpret_cast<const char*>(&size), sizeof(size));
    bytes.append(payload);
    return StateFile::write(path,bytes,keepPrevious,error);
}
bool LibretroHost::loadState(int slot, QString& error, StateLoadError* failure) {
    if (failure) *failure = StateLoadError::Failed;
    if (!loaded_ || slot < 0 || slot > 9) { error = Localization::text(QStringLiteral("Нет игры или неверный слот сохранения.")); return false; }
    StateLoadError result = StateLoadError::Failed;
    const bool loaded = loadStateFromFile(saveReadPath(QStringLiteral("states"), QStringLiteral(".slot%1.krs").arg(slot)), error, &result);
    if (failure) *failure = result;
    if (result == StateLoadError::Missing)
        error = Localization::text(QStringLiteral("Сохранение в слоте %1 не найдено")).arg(slot);
    return loaded;
}
bool LibretroHost::loadStateFromFile(const QString& path, QString& error, StateLoadError* failure) {
    if (failure) *failure = StateLoadError::Failed;
    if (!loaded_ || path.isEmpty()) { error = Localization::text(QStringLiteral("Нет игры или не выбран файл сохранения.")); return false; }
    if (isCd() && discEjected()) { error = Localization::text(QStringLiteral("Закройте привод перед загрузкой состояния.")); return false; }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        if (!QFileInfo::exists(file.fileName())) {
            if (failure) *failure = StateLoadError::Missing;
            error = Localization::text(QStringLiteral("Файл сохранения не найден: %1")).arg(path);
        } else {
            error = Localization::text(QStringLiteral("Не удалось прочитать сохранение: %1")).arg(file.errorString());
        }
        return false;
    }
    constexpr qsizetype maximumFileSize = stateHeaderSize + maxStateSize + ScriptStateEnvelope::MaximumOverhead;
    const qint64 fileSize = file.size();
    if (fileSize < stateHeaderSize || fileSize > maximumFileSize) { error = Localization::text(QStringLiteral("Неверный размер сохранения.")); return false; }
    const auto bytes = file.read(fileSize + 1);
    if (bytes.size() != fileSize) { error = Localization::text(QStringLiteral("Неверный размер сохранения.")); return false; }
    if (bytes.left(8) != stateMagic || bytes.mid(8,32) != romHash_ || bytes.mid(40,32) != stateCoreIdentity()) {
        error = Localization::text(QStringLiteral("Сохранение относится к другой игре или сборке ядра.")); return false;
    }
    const quint32 size = qFromBigEndian<quint32>(bytes.constData() + 104);
    const auto packed = QByteArray::fromRawData(bytes.constData() + stateHeaderSize, bytes.size() - stateHeaderSize);
    QByteArray payload, scriptData;
    if (size != quint32(packed.size()) || bytes.mid(72,32) != digest(packed) ||
        !ScriptStateEnvelope::split(packed, payload, scriptData) || payload.size() > maxStateSize ||
        (!scriptData.isEmpty() && validateScriptData && !validateScriptData(scriptData))) {
        error = Localization::text(QStringLiteral("Сохранение повреждено.")); return false;
    }
    QByteArray native = payload;
    QByteArray progress;
    if (payload.startsWith(achievementStateMagic)) {
        if (payload.size() < 16) { error = Localization::text(QStringLiteral("Повреждён прогресс достижений в сохранении.")); return false; }
        const quint32 nativeSize = qFromBigEndian<quint32>(payload.constData() + 8);
        const quint32 progressSize = qFromBigEndian<quint32>(payload.constData() + 12);
        if (!nativeSize || nativeSize > maxStateSize || progressSize > maxAchievementProgressSize ||
            quint64(nativeSize) + quint64(progressSize) + 16 != quint64(payload.size())) {
            error = Localization::text(QStringLiteral("Повреждён прогресс достижений в сохранении.")); return false;
        }
        native = payload.mid(16, nativeSize);
        progress = payload.mid(16 + nativeSize, progressSize);
    }
    if (!unserialize(native)) { error = Localization::text(QStringLiteral("Ядро отклонило сохранение.")); return false; }
    // A native MD state carries the FM engine that owns its register history.
    // Keep the live option in step with it for netplay and later core option updates.
    if (api_->ym2612_backend && api_->system_hw && (api_->system_hw() & 0x81u) == 0x80u) {
        const int backend = api_->ym2612_backend();
        const auto current = variables_.find(ym2612Key);
        if (current != variables_.end() && (backend || current->second.startsWith("nuked"))) {
            const QByteArray restored = backend == 2 ? "nuked (ym3438)" : ym2612Model(backend == 1);
            if (current->second != restored && !setCoreOption(ym2612Key, restored, error)) return false;
        }
    }
    if (restoreAchievementProgress) restoreAchievementProgress(progress);
    if (restoreScriptData) restoreScriptData(scriptData);
    if (failure) *failure = StateLoadError::None;
    audio_.clear();
    return true;
}
bool LibretroHost::flushSaveRam(QString& error) {
    const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
    return updateSaveRam(now, true, error);
}
bool LibretroHost::pollSaveRam(qint64 nowMs, QString& error) {
    return updateSaveRam(nowMs, false, error);
}
bool LibretroHost::updateSaveRam(qint64 nowMs, bool force, QString& error) {
    if (linkParent_) return true;
    error.clear();
    if (!loaded_ || !saveRamWritable_ || moviePlayback_ || networkReadOnly_) return true;
    if (hasCdHardware()) {
        // An unmodified CD core retains its own unload writer. Paprium is a
        // cartridge and may also expose ordinary SRAM below.
        if (api_->get_bram) for (unsigned index = 0; index < 2; ++index) {
            const void* data = nullptr; size_t size = 0; const char* rawPath = nullptr;
            if (!api_->get_bram(index, &data, &size, &rawPath)) continue;
            const QString path = QDir::cleanPath(QDir::fromNativeSeparators(QString::fromUtf8(rawPath)));
            const QString saveRoot = QDir::cleanPath(QDir::fromNativeSeparators(QString::fromUtf8(activeSavePath()))) + '/';
            if (!path.startsWith(saveRoot) || !path.endsWith(QLatin1String(".brm")) ||
                size > 64 * 1024 * 1024) {
                error = Localization::text(QStringLiteral("Ядро вернуло некорректный путь или размер BRAM."));
                return false;
            }
            if (!batterySave_.update(path, data, qsizetype(size), nowMs, force, false, error))
                return false;
        }
        if (isCd() || megaLd_) return true;
    }
    for (unsigned id : {RETRO_MEMORY_SAVE_RAM, RETRO_MEMORY_RTC}) {
        const auto size = saveMemorySizes_[id == RETRO_MEMORY_RTC ? 1 : 0];
        const auto data = api_->get_memory_data(id);
        if (!size || !data) continue;
        const auto path = QDir(dataFolder(QStringLiteral("saves"))).filePath(
            gameKey_ + (id == RETRO_MEMORY_RTC ? ".rtc" : ".srm"));
        if (size > size_t(maxStateSize)) {
            error = Localization::text(QStringLiteral("Ядро вернуло неверный размер памяти сохранения.")); return false;
        }
        if (!batterySave_.update(path, data, qsizetype(size), nowMs, force,
                                 id == RETRO_MEMORY_SAVE_RAM, error)) return false;
    }
    return true;
}
void LibretroHost::rememberEmptyCdBackup() {
    if (cdSavePath_.isEmpty() || !api_->get_bram) return;
    for (unsigned index = 0; index < 2; ++index) {
        const void* data = nullptr;
        size_t size = 0;
        const char* rawPath = nullptr;
        if (api_->get_bram(index, &data, &size, &rawPath) && size && size <= 1024 * 1024)
            batterySave_.rememberUnwritten(QDir::cleanPath(QDir::fromNativeSeparators(QString::fromUtf8(rawPath))),
                                           data, qsizetype(size));
    }
}
bool LibretroHost::restoreSaveRam(QString& error) {
    if (linkParent_) return true;
    if (isCd() || megaLd_) { rememberEmptyCdBackup(); return true; }
    for (unsigned id : {RETRO_MEMORY_SAVE_RAM, RETRO_MEMORY_RTC}) {
        const auto size = saveMemorySizes_[id == RETRO_MEMORY_RTC ? 1 : 0];
        auto data = api_->get_memory_data(id);
        if (!size || !data) continue;
        const bool irataFlash = id == RETRO_MEMORY_SAVE_RAM &&
            api_->sms_irata_flash_active && api_->sms_irata_flash_active();
        if (irataFlash && size > size_t(maxStateSize)) {
            error = Localization::text(QStringLiteral("Ядро вернуло неверный размер памяти сохранения.")); return false;
        }
        QFile file(saveReadPath(QStringLiteral("saves"), id == RETRO_MEMORY_RTC ? QStringLiteral(".rtc") : QStringLiteral(".srm")));
        if (!file.exists()) {
            // This flash starts with the loaded program, not erased SRAM. Only
            // an in-game program/erase operation should create its first save.
            if (irataFlash)
                batterySave_.rememberUnwritten(QDir(dataFolder(QStringLiteral("saves"))).filePath(
                    gameKey_ + QStringLiteral(".srm")), data, qsizetype(size));
            continue;
        }
        const bool paprium = id == RETRO_MEMORY_SAVE_RAM && api_->paprium_active && api_->paprium_active() &&
            api_->paprium_import_legacy;
        const bool opened = file.open(QIODevice::ReadOnly);
        const bool legacy = paprium && opened && file.size() == 0x10000;
        if (!opened || file.size() <= 0 || (!legacy && file.size() > qint64(size)) ||
            ((id == RETRO_MEMORY_RTC || irataFlash || (paprium && !legacy)) && file.size() != qint64(size))) {
            error = Localization::text(QStringLiteral("Память сохранения имеет неверный размер или недоступна; файл не загружен.")); return false;
        }
        const auto bytes = file.readAll();
        if (bytes.size() != file.size()) { error = Localization::text(QStringLiteral("Ошибка чтения памяти сохранения.")); return false; }
        if (legacy) {
            if (!api_->paprium_import_legacy(bytes.constData(), size_t(bytes.size()))) {
                error = Localization::text(QStringLiteral("Повреждённая память сохранения оставлена без изменений: %1")).arg(file.fileName());
                return false;
            }
            // Migrate on the usual battery flush, respecting playback and netplay.
            const auto target = QDir(dataFolder(QStringLiteral("saves"))).filePath(gameKey_ + QStringLiteral(".srm"));
            if (file.fileName() == target) batterySave_.rememberLegacy(target, bytes);
            continue;
        }
        // Genesis Plus GX reports trimmed SRAM after retro_run, but full capacity before it.
        // Accept old trimmed SRAM saves; flash must preserve the complete program image.
        if (id == RETRO_MEMORY_SAVE_RAM && !irataFlash) std::memset(data, 0xff, size);
        std::memcpy(data, bytes.constData(), size_t(bytes.size()));
    }
    return true;
}
bool LibretroHost::environment(unsigned command, void* data) {
    auto* h = active_;
    if (!h) return false;
    switch (command) {
    case RETRO_ENVIRONMENT_GET_GAME_INFO_EXT:
        if (!h->contentInfoActive_ || !data) return false;
        *static_cast<const retro_game_info_ext**>(data) = &h->contentInfo_;
        return true;
    case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY: *static_cast<const char**>(data) = h->systemPath_.constData(); return true;
    case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY: *static_cast<const char**>(data) = h->activeSavePath().constData(); return true;
    case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT: {
        const auto format = *static_cast<retro_pixel_format*>(data);
        if (format != RETRO_PIXEL_FORMAT_0RGB1555 && format != RETRO_PIXEL_FORMAT_RGB565 && format != RETRO_PIXEL_FORMAT_XRGB8888) return false;
        h->pixelFormat_ = format; return true;
    }
    case RETRO_ENVIRONMENT_GET_CAN_DUPE: *static_cast<bool*>(data) = true; return true;
    case RETRO_ENVIRONMENT_GET_INPUT_BITMASKS: return true;
    case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE:
        *static_cast<bool*>(data) = h->variablesUpdated_; h->variablesUpdated_ = false; return true;
    case RETRO_ENVIRONMENT_GET_CORE_OPTIONS_VERSION: *static_cast<unsigned*>(data) = 0; return true;
    case RETRO_ENVIRONMENT_SET_VARIABLES: {
        auto* vars = static_cast<const retro_variable*>(data);
        for (; vars && vars->key; ++vars) {
            const QByteArray value(vars->value);
            const auto start = value.indexOf(';');
            if (start >= 0) {
                const auto choices = value.mid(start + 1).trimmed().split('|');
                h->variableValues_[vars->key] = choices;
                const auto selected = h->optionOverrides_.find(vars->key);
                h->variables_[vars->key] = selected != h->optionOverrides_.end() && choices.contains(selected->second)
                    ? selected->second : choices.first();
            }
        }
        return true;
    }
    case RETRO_ENVIRONMENT_GET_VARIABLE: {
        auto* var = static_cast<retro_variable*>(data);
        const auto found = h->variables_.find(var->key);
        var->value = found == h->variables_.end() ? nullptr : found->second.constData();
        return found != h->variables_.end();
    }
    case RETRO_ENVIRONMENT_SET_GEOMETRY:
        if (!data || !validGeometry(*static_cast<retro_game_geometry*>(data))) return false;
        h->av_.geometry = *static_cast<retro_game_geometry*>(data); return true;
    case RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO:
        if (!data || !validAvInfo(*static_cast<retro_system_av_info*>(data))) return false;
        h->av_ = *static_cast<retro_system_av_info*>(data); return true;
    case RETRO_ENVIRONMENT_GET_LANGUAGE: *static_cast<unsigned*>(data) = RETRO_LANGUAGE_ENGLISH; return true;
    case RETRO_ENVIRONMENT_SET_MESSAGE: {
        const auto* msg = static_cast<retro_message*>(data);
        if (!h->rewindPreview_ && h->message && msg && msg->msg) h->message(QString::fromUtf8(msg->msg));
        return true;
    }
    case RETRO_ENVIRONMENT_GET_VFS_INTERFACE: {
        auto* request = static_cast<retro_vfs_interface_info*>(data);
        if (!request || request->required_interface_version > 3) return false;
        request->required_interface_version = 3;
        request->iface = CoreFileSystem::interface();
        return true;
    }
    case RETRO_ENVIRONMENT_SET_DISK_CONTROL_INTERFACE:
        // GPX unregisters after a cartridge load, but registers only at init.
        // Retain the callbacks as a capability; isCd() gates their use.
        if (data) h->disk_ = *static_cast<const retro_disk_control_callback*>(data);
        return true;
    case RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE:
        if (!data) return false;
        *static_cast<int*>(data) = (h->videoEnabled_ ? 1 : 0) | (h->audioEnabled_ ? 2 : 0);
        return true;
    case RETRO_ENVIRONMENT_SET_SUPPORT_NO_GAME:
    case RETRO_ENVIRONMENT_SET_PERFORMANCE_LEVEL:
    case RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS:
    case RETRO_ENVIRONMENT_SET_CONTROLLER_INFO:
    case RETRO_ENVIRONMENT_SET_SERIALIZATION_QUIRKS: return true;
    case RETRO_ENVIRONMENT_SET_MEMORY_MAPS: {
        if (!data) return false;
        const auto* map = static_cast<const retro_memory_map*>(data);
        if (map->num_descriptors > h->achievementDescriptors_.size() ||
            (map->num_descriptors && !map->descriptors)) return false;
        h->resetAchievementMemory();
        h->achievementDescriptorCount_ = unsigned(map->num_descriptors);
        for (unsigned i = 0; i < h->achievementDescriptorCount_; ++i) {
            h->achievementDescriptors_[i] = map->descriptors[i];
            // The core's descriptor array is stack-local. Only pointer values
            // to core-owned memory survive the callback, not descriptor text.
            h->achievementDescriptors_[i].addrspace = nullptr;
        }
        return true;
    }
    default: return false;
    }
}
void LibretroHost::video(const void* data, unsigned width, unsigned height, size_t pitch) {
    auto* h = active_;
    if (!h) return;
    if (!h->videoEnabled_ || !data || data == RETRO_HW_FRAME_BUFFER_VALID || !width || !height || width > 4096 || height > 4096) {
        h->spriteOwnership_ = {};
        return;
    }
    const size_t bpp = h->pixelFormat_ == RETRO_PIXEL_FORMAT_XRGB8888 ? 4 : 2;
    if (pitch < width * bpp) { h->spriteOwnership_ = {}; return; }
    QImage result;
    if (bpp == 2) {
        // Qt uses its optimized RGB565/555 converter; the wrapped core buffer
        // is read-only and convertToFormat owns the resulting frame pixels.
        const QImage wrapped(static_cast<const uchar*>(data), int(width), int(height), qsizetype(pitch),
            h->pixelFormat_ == RETRO_PIXEL_FORMAT_RGB565 ? QImage::Format_RGB16 : QImage::Format_RGB555);
        result = wrapped.convertToFormat(QImage::Format_RGB32);
    } else {
        result = QImage(int(width), int(height), QImage::Format_RGB32);
        if (!result.isNull()) for (unsigned y = 0; y < height; ++y) {
            const auto* source = static_cast<const uchar*>(data) + pitch*y;
            auto* out = reinterpret_cast<QRgb*>(result.scanLine(int(y)));
            for (unsigned x = 0; x < width; ++x) {
                quint32 pixel; std::memcpy(&pixel,source+x*4,4); out[x] = pixel | 0xff000000u;
            }
        }
    }
    if (result.isNull()) { h->spriteOwnership_ = {}; return; }
    unsigned nativeWidth = 0, nativeHeight = 0;
    const QSize reportedNative =
        h->api_->native_video_size && h->api_->native_video_size(&nativeWidth, &nativeHeight)
            ? QSize(int(nativeWidth), int(nativeHeight)) : QSize();
    if (VideoFrameGeometry::validSize(reportedNative)) {
        if (reportedNative != result.size())
            VideoFrameGeometry::setNativeSize(result, reportedNative);
    } else {
        // Compatibility with older core binaries without the exact native-size
        // getter. GPX filters before the optional SMS side-border crop.
        const auto filter = h->variables_.find("genesis_plus_gx_blargg_ntsc_filter");
        if (filter != h->variables_.end() && filter->second != "disabled") {
            const int full = int(h->av_.geometry.base_width);
            const int crop = full - int(width);
            int nativeFull = 0;
            if (h->api_->features && (h->api_->features() & 2u)) {
                if (full > 0 && !(full & 1)) nativeFull = full / 2;
            } else {
                // The core's actual viewport widths, including GG crop and
                // horizontal overscan. H40 uses 4->8; all others use 3->7.
                for (const int candidate : {160, 256, 270, 284, 320, 334}) {
                    const int filtered = candidate >= 320
                        ? ((candidate - 3) / 4 + 1) * 8
                        : (candidate / 3 + 1) * 7;
                    if (filtered == full) { nativeFull = candidate; break; }
                }
            }
            if (nativeFull > 0 && crop >= 0 && crop <= 40 && crop % 20 == 0) {
                const QSize native(nativeFull - crop * 2 / 5, int(height));
                if (VideoFrameGeometry::validSize(native) && native != result.size())
                    VideoFrameGeometry::setNativeSize(result, native);
            }
        }
    }
    // The optional native mask is already ready at this callback boundary.
    // Keep it paired with exactly this clean frame; no core buffer lifetime
    // crosses to the GUI or rewind/recording storage.
    unsigned hintWidth = 0, hintHeight = 0; size_t hintPitch = 0;
    const uint8_t* hint = h->spriteOwnershipEnabled_ && h->api_->sprite_hint
        ? h->api_->sprite_hint(&hintWidth,&hintHeight,&hintPitch) : nullptr;
    if (hint && hintWidth == width && hintHeight == height &&
        hintPitch >= width && hintPitch <= 65536) {
        if (h->spriteOwnership_.size() != result.size())
            h->spriteOwnership_ = QImage(result.size(),QImage::Format_Grayscale8);
        if (!h->spriteOwnership_.isNull()) {
            auto* pixels = h->spriteOwnership_.bits(); // Detach once if the GUI retains the last mask.
            const qsizetype stride = h->spriteOwnership_.bytesPerLine();
            for (unsigned y = 0; y < height; ++y)
                std::memcpy(pixels + y*stride,hint + y*hintPitch,width);
        }
    } else h->spriteOwnership_ = {};
    h->frame_ = std::move(result);
}
void LibretroHost::audioSample(int16_t left, int16_t right) { const int16_t samples[2]{left,right}; audioBatch(samples,1); }
size_t LibretroHost::audioBatch(const int16_t* data, size_t frames) {
    auto* h = active_;
    if (h && h->audioEnabled_ && data && frames <= 192000 && h->audio_.size() + qsizetype(frames * 4) <= 768000)
        h->audio_.append(reinterpret_cast<const char*>(data), qsizetype(frames * 4));
    return frames;
}
void LibretroHost::inputPoll() {}
int16_t LibretroHost::inputState(unsigned port, unsigned device, unsigned, unsigned id) {
    if (!active_ || port >= active_->callbackPlayers_.size()) return 0;
    const int owner = active_->callbackPlayers_[port];
    const unsigned baseDevice = device & RETRO_DEVICE_MASK;
    if (owner < 0 || !active_->controllerConnected_[owner])
        return baseDevice == RETRO_DEVICE_LIGHTGUN && id == RETRO_DEVICE_ID_LIGHTGUN_IS_OFFSCREEN;
    auto mask = active_->buttons_[owner];
    if (port == 0 && active_->contentExtension_ == "sms")
        mask |= (active_->buttons_[0] | active_->buttons_[1]) & (1u << RETRO_DEVICE_ID_JOYPAD_START);
    if (baseDevice == RETRO_DEVICE_LIGHTGUN) {
        if (unsigned(owner) >= active_->gunAim_.size()) return 0;
        const auto& aim = active_->gunAim_[owner];
        const bool reload = (mask & (1u << 2)) != 0;
        switch (id) {
        case RETRO_DEVICE_ID_LIGHTGUN_SCREEN_X: return aim.x;
        case RETRO_DEVICE_ID_LIGHTGUN_SCREEN_Y: return aim.y;
        case RETRO_DEVICE_ID_LIGHTGUN_IS_OFFSCREEN: return aim.offscreen || reload;
        case RETRO_DEVICE_ID_LIGHTGUN_TRIGGER: return reload || (mask & (1u << 1));
        case RETRO_DEVICE_ID_LIGHTGUN_AUX_A: return !!(mask & 1u);
        case RETRO_DEVICE_ID_LIGHTGUN_AUX_B: return !!(mask & (1u << 8));
        case RETRO_DEVICE_ID_LIGHTGUN_START: return !!(mask & (1u << 3));
        default: return 0;
        }
    }
    if (baseDevice == RETRO_DEVICE_MOUSE && unsigned(owner) < active_->gunAim_.size()) {
        const auto& position=active_->gunAim_[owner];
        switch(id) {
        case RETRO_DEVICE_ID_MOUSE_X:return position.x;
        case RETRO_DEVICE_ID_MOUSE_Y:return position.y;
        case RETRO_DEVICE_ID_MOUSE_LEFT:return !!(mask&(1u<<1));
        case RETRO_DEVICE_ID_MOUSE_RIGHT:return !!(mask&1u);
        case RETRO_DEVICE_ID_MOUSE_WHEELDOWN:return !!(mask&(1u<<8));
        case RETRO_DEVICE_ID_MOUSE_MIDDLE:return !!(mask&(1u<<3));
        default:return 0;
        }
    }
    if (baseDevice == RETRO_DEVICE_ANALOG && unsigned(owner)<active_->gunAim_.size())
        return id==RETRO_DEVICE_ID_ANALOG_X?active_->gunAim_[owner].x:0;
    if (baseDevice != RETRO_DEVICE_JOYPAD) return 0;
    if (id == RETRO_DEVICE_ID_JOYPAD_MASK) return int16_t(mask);
    return id < 16 && (mask & (1u << id)) ? 1 : 0;
}

void LibretroHost::setAccessoryInput(const std::array<uint8_t,KR_PICO_INPUT_BYTES>& input) {
    if (isSC3000()) {
        static constexpr uint8_t empty[ScKeyboard::Bytes]{};
        Activation scope(this);
        api_->sc_input(input[0]==ScKeyboard::Tag ? input.data()+1 : empty, sizeof(empty));
    } else if (isPico() && input[0]!=ScKeyboard::Tag) setPicoInput(input);
}

void LibretroHost::setPicoInput(const std::array<uint8_t,KR_PICO_INPUT_BYTES>& input) {
    if(isPico() && api_->pico_input) {
        auto value=input;if(!value[0]){value={};value[0]=1;value[1]=255;}
        picoDisplayInput_=value; Activation scope(this);api_->pico_input(value.data(),value.size());
    }
}

unsigned LibretroHost::picoPage() const {
    if (!isPico() || !api_->pico_page) return 0;
    Activation scope(const_cast<LibretroHost*>(this));
    return api_->pico_page();
}
