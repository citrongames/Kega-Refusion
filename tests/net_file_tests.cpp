#include "net/NetFileTransfer.h"
#include "net/NetTransferWorker.h"
#include <QCoreApplication>
#include <QDataStream>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif
#include <cstdlib>
#include <cstdio>
#include <utility>

namespace {
void check(bool ok, const char* label) {
    if (!ok) { std::fprintf(stderr, "net file test failed: %s\n", label); std::abort(); }
}
void put(const QString& path, const QByteArray& contents) {
    QFile file(path);
    check(file.open(QIODevice::WriteOnly), "create fixture");
    check(file.write(contents) == contents.size(), "write fixture");
}
QByteArray storedRomArchive(const QByteArray& name, const QByteArray& data) {
    // A generated, uncompressed ZIP keeps archive coverage self-contained.
    quint32 crc = 0xffffffffu;
    for (const char value : data) {
        crc ^= quint8(value);
        for (int bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u)));
    }
    crc ^= 0xffffffffu;
    QByteArray bytes;
    QDataStream zip(&bytes, QIODevice::WriteOnly);
    zip.setByteOrder(QDataStream::LittleEndian);
    const quint32 size = quint32(data.size());
    const quint16 nameSize = quint16(name.size());
    zip << quint32(0x04034b50) << quint16(20) << quint16(0) << quint16(0)
        << quint16(0) << quint16(0) << crc << size << size << nameSize << quint16(0);
    zip.writeRawData(name.constData(), name.size());
    zip.writeRawData(data.constData(), data.size());
    const quint32 directoryOffset = quint32(bytes.size());
    zip << quint32(0x02014b50) << quint16(20) << quint16(20) << quint16(0)
        << quint16(0) << quint16(0) << quint16(0) << crc << size << size << nameSize
        << quint16(0) << quint16(0) << quint16(0) << quint16(0) << quint32(0) << quint32(0);
    zip.writeRawData(name.constData(), name.size());
    const quint32 directorySize = quint32(bytes.size()) - directoryOffset;
    zip << quint32(0x06054b50) << quint16(0) << quint16(0) << quint16(1)
        << quint16(1) << directorySize << directoryOffset << quint16(0);
    check(zip.status() == QDataStream::Ok, "write generated ROM archive");
    return bytes;
}
QString transfer(NetFileTransfer::Prepared prepared, const QString& destination,
                 const QByteArray& expectedRom = {}) {
    QString error;
    const auto parsed = NetFileTransfer::Manifest::fromBytes(prepared.manifest.toBytes(), &error);
    check(bool(parsed), "manifest roundtrip");
    NetFileTransfer::Sender sender(std::move(prepared));
    NetFileTransfer::Receiver receiver;
    check(receiver.begin(*parsed, destination, &error), "begin download");
    if (auto first = receiver.nextRequest()) {
        auto chunk = sender.readChunk(*first, &error);
        check(bool(chunk), "first chunk");
        auto altered = *chunk;
        altered.data[0] ^= 1;
        check(!receiver.writeChunk(altered, &error), "reject corrupt chunk");
        check(receiver.writeChunk(*chunk, &error), "accept first chunk");
        receiver.cancel();
        NetFileTransfer::Receiver resumed;
        check(resumed.begin(*parsed, destination, &error), "resume download");
        check(resumed.bytesReceived() == chunk->data.size(), "verified resume offset");
        while (auto request = resumed.nextRequest()) {
            auto next = sender.readChunk(*request, &error);
            check(bool(next) && resumed.writeChunk(*next, &error), "stream chunk");
        }
        check(resumed.complete(), "download complete");
        const QString path = resumed.completedPath();
        if (!expectedRom.isEmpty()) {
            QFile downloaded(path);
            check(downloaded.open(QIODevice::ReadOnly) && downloaded.readAll() == expectedRom,
                  "received exact effective ROM bytes");
        }
        QFile changed(path);
        check(changed.open(QIODevice::WriteOnly | QIODevice::Append), "modify completed fixture");
        check(changed.write("x", 1) == 1, "modify completed contents");
        changed.close();
        NetFileTransfer::Receiver repeat;
        check(!repeat.begin(*parsed, destination, &error), "never overwrite existing media");
        return path;
    }
    check(false, "request exists");
    return {};
}
}

static void checkTemporaryCleanup(const QTemporaryDir& directory) {
    QString error;
#ifdef Q_OS_WIN
    {
        auto blocked=NetFileTransfer::TemporaryArea::create(directory.path(),NetFileTransfer::TemporaryArea::Kind::Downloads,&error);
        check(bool(blocked),"locked-file cleanup area");
        const QString blockedRoot=blocked->directory(),payload=blockedRoot+"/game.md";
        put(payload,"temporary ROM");
        HANDLE file=CreateFileW(reinterpret_cast<LPCWSTR>(payload.utf16()),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
        check(file!=INVALID_HANDLE_VALUE,"lock downloaded ROM");
        const bool removed=NetFileTransfer::TemporaryArea::cleanupOwned(blockedRoot,&error);
        const bool retained=QFileInfo::exists(blockedRoot+"/.owned");
        CloseHandle(file);
        check(!removed&&retained,"failed cleanup lost ownership marker");
        blocked.reset();NetFileTransfer::TemporaryArea::cleanupStale(directory.path());
        check(!QFileInfo::exists(blockedRoot),"next launch did not retry locked-file cleanup");
    }
#endif
    auto locked = NetFileTransfer::TemporaryArea::create(
        directory.path(), NetFileTransfer::TemporaryArea::Kind::Downloads, &error);
    check(bool(locked), "locked download area");
    auto stale = NetFileTransfer::TemporaryArea::create(
        directory.path(), NetFileTransfer::TemporaryArea::Kind::Downloads, &error);
    check(bool(stale), "stale download area");
    const QString stalePath = stale->directory();
    stale.reset();
    NetFileTransfer::TemporaryArea::cleanupStale(directory.path());
    check(QFileInfo::exists(locked->directory()), "active instance download retained");
    check(!QFileInfo::exists(stalePath), "stale download removed");
    check(QFileInfo::exists(directory.filePath("media/game.md")), "user ROM retained");

}

int main(int argc, char** argv) {
    QCoreApplication application(argc, argv);
    QTemporaryDir directory;
    check(directory.isValid(), "temporary directory");
    QDir root(directory.path());
    check(root.mkpath("media") && root.mkpath("downloads"), "fixture directories");
    QString error;

    const QByteArray rom(150000, 'R');
    put(directory.filePath("media/game.md"), rom);
    checkTemporaryCleanup(directory);
    if(application.arguments().contains("--cleanup-only")) {
        std::puts("PASS temporary cleanup: live session retained, stale session removed, user ROM preserved; Windows locked file retains marker and cleans on retry");return 0;
    }
    {
        NetTransferWorker worker;
        bool succeeded=false,finished=false;
        QObject::connect(&worker,&NetTransferWorker::prepared,&application,
            [&](const QByteArray& bytes,const QString&){finished=true;succeeded=!bytes.isEmpty();});
        const auto path=directory.filePath("media/game.md");
        const auto cancelled=worker.beginPreparation();
        QMetaObject::invokeMethod(&worker,[&,cancelled]{worker.prepare(path,-1,{},1,cancelled);},Qt::QueuedConnection);
        worker.requestCancel();
        QCoreApplication::processEvents();
        check(finished && !succeeded,"queued preparation ignored cancellation before starting");
        const auto stale=worker.beginPreparation();
        const auto current=worker.beginPreparation();
        check(stale->load() && !current->load(),"replacement preparation did not cancel its predecessor");
        finished=succeeded=false;
        worker.prepare(path,-1,{},2,stale);
        check(finished && !succeeded && !current->load(),"stale job reset cancellation or affected new job");
        // Receiver cleanup can already be queued when the user selects a new ROM.
        worker.cancel();
        finished=succeeded=false;
        worker.prepare(path,-1,{},3,current);
        check(finished && succeeded,"receiver cleanup cancelled a newer source preparation");
        worker.requestCancel();
        check(current->load(),"running preparation cancellation was lost");
    }

    put(directory.filePath("media/local.MMI"),QByteArray(512,char(0x55)));
    check(!NetFileTransfer::prepare(directory.filePath("media/local.MMI"),{},&error) && error.contains("local-only"),
          "MMI must be rejected before network hashing/transfer");
    put(directory.filePath("media/mmi-reference.cue"),"FILE \"local.MMI\" BINARY\nTRACK 01 MODE1/2352\nINDEX 01 00:00:00\n");
    check(!NetFileTransfer::prepare(directory.filePath("media/mmi-reference.cue"),{},&error) && error.contains("local-only"),
          "MMI CUE reference must be rejected before network hashing/transfer");
    const QString mmiArchive=directory.filePath("media/laser.zip");
    put(mmiArchive,storedRomArchive("local.mmi",QByteArray(512,char(0x55))));
    check(RomArchive::list(mmiArchive,&error).isEmpty() && !error.isEmpty(),"MMI archive must be rejected before extraction");
    auto cartridge = NetFileTransfer::prepare(directory.filePath("media/game.md"), {}, &error);
    check(bool(cartridge), "prepare cartridge");
    const QByteArray manifest = cartridge->manifest.toBytes();
    QByteArray altered = manifest;
    altered.replace("game.md", "bad_.md");
    check(!NetFileTransfer::Manifest::fromBytes(altered, &error), "reject changed manifest");
    transfer(std::move(*cartridge), directory.filePath("downloads"));

    put(directory.filePath("media/track.bin"), QByteArray(100000, 'D'));
    put(directory.filePath("media/disc.cue"),
        "FILE \"track.bin\" BINARY\nTRACK 01 MODE1/2352\nINDEX 01 00:00:00\n");
    auto cue = NetFileTransfer::prepare(directory.filePath("media/disc.cue"), {}, &error);
    check(bool(cue) && cue->manifest.files.size() == 2, "prepare CUE and referenced track");
    check(cue->sources.last().contents.contains("game_track01.bin"), "rewrite CUE reference");
    put(directory.filePath("media/list.m3u"), "disc.cue\n");
    auto playlist = NetFileTransfer::prepare(directory.filePath("media/list.m3u"), {}, &error);
    check(bool(playlist) && playlist->manifest.files.size() == 3, "prepare M3U media only");
    check(playlist->sources.last().contents.contains("disc0.cue"), "rewrite M3U reference");

    // Two-file CUE, two-disc playlist and standalone Paprium ROM all round-trip
    // through the same manifest, chunk and final-file checks as cartridges.
    put(directory.filePath("media/music.mp3"), QByteArray(90000, 'M'));
    put(directory.filePath("media/disc.cue"),
        "FILE \"track.bin\" BINARY\nTRACK 01 MODE1/2352\n"
        "INDEX 01 00:00:00\nFILE \"music.mp3\" MP3\n"
        "TRACK 02 AUDIO\nINDEX 01 00:00:00\n");
    auto multiCue = NetFileTransfer::prepare(directory.filePath("media/disc.cue"), {}, &error);
    check(bool(multiCue) && multiCue->manifest.files.size() == 3, "multi-file CUE manifest");
    check(multiCue->manifest.entry == "game.cue", "preserve CUE basename");
    {
        auto area = NetFileTransfer::TemporaryArea::create(
            directory.path(), NetFileTransfer::TemporaryArea::Kind::Downloads, &error);
        check(bool(area), "create temporary download area");
        NetFileTransfer::Sender sender(std::move(*multiCue));
        NetFileTransfer::Receiver receiver;
        check(receiver.begin(sender.manifest(), directory.path(), &error, area->directory()),
              "begin isolated CUE download");
        while (auto request = receiver.nextRequest()) {
            const auto chunk = sender.readChunk(*request, &error);
            check(bool(chunk) && receiver.writeChunk(*chunk, &error), "stream CUE and MP3");
        }
        check(receiver.complete(), "multi-file CUE complete");
        QFile cueFile(receiver.completedPath());
        check(cueFile.open(QIODevice::ReadOnly) &&
              cueFile.readAll().contains("game_track02.mp3"), "downloaded CUE references MP3");
        check(QFileInfo::exists(QFileInfo(receiver.completedPath()).absolutePath() +
                                "/game_track02.mp3"), "downloaded MP3 present");
        cueFile.close(); // Real core releases the disc before queued cleanup.
        check(NetFileTransfer::TemporaryArea::cleanupOwned(area->directory(), &error),
              "clean owned download area");
        check(!QFileInfo::exists(area->directory()), "temporary download removed");
        check(QFileInfo::exists(directory.filePath("media/music.mp3")),
              "source MP3 preserved");
    }
    put(directory.filePath("media/track2.bin"), QByteArray(20000, '2'));
    put(directory.filePath("media/disc2.cue"),
        "FILE \"track2.bin\" BINARY\nTRACK 01 MODE1/2352\n");
    put(directory.filePath("media/list.m3u"), "disc.cue\ndisc2.cue\n");
    auto multiPlaylist = NetFileTransfer::prepare(directory.filePath("media/list.m3u"), {}, &error);
    check(bool(multiPlaylist) && multiPlaylist->manifest.files.size() == 6,
          "playlist includes both CUEs and all tracks");
    check(multiPlaylist->manifest.entry == "game.m3u", "preserve playlist basename");
    check(root.mkpath("media/paprium"), "Paprium directory");
    QByteArray papriumRom(0x800000, 'P');
    papriumRom.replace(0x182, 12, " T-574120-00");
    put(directory.filePath("media/Paprium.bin"), papriumRom);
    put(directory.filePath("media/paprium/01 Theme of Paprium.mp3"), QByteArray(10000, 'A'));
    put(directory.filePath("media/02 90's Acid Dub Character Select.mp3"), QByteArray(11000, 'B'));
    put(directory.filePath("media/paprium/unrelated.mp3"), QByteArray(1000, 'X'));
    auto paprium = NetFileTransfer::prepare(directory.filePath("media/Paprium.bin"), {}, &error);
    check(bool(paprium) && paprium->manifest.files.size() == 1, "Paprium sends only the ROM");
    check(paprium->manifest.entry == "game.bin", "preserve Paprium basename");
    bool theme = false, select = false;
    for (const auto& file : paprium->manifest.files) {
        theme |= file.name == "01 Theme of Paprium.mp3";
        select |= file.name == "02 90's Acid Dub Character Select.mp3";
        check(file.name != "unrelated.mp3", "exclude unrelated music");
    }
    check(!theme && !select, "Paprium excludes both adjacent and nested MP3s");

    check(paprium->manifest.totalSize == papriumRom.size(), "Paprium transfer has no audio dependencies");

    // Numbered soundtracks follow cartridge hardware, independent of ROM name.
    check(root.mkpath("numbered/nested"), "numbered soundtrack directory");
    QByteArray yx5200Rom(0x10000, '\0');
    const QByteArray uartWriter = QByteArray::fromHex(
        "43f900a130001010122f000f00410100e34974097601c601020000fe80031280e249363c004751cbfffe51caffe8");
    yx5200Rom.replace(0x400, uartWriter.size(), uartWriter);
    put(directory.filePath("numbered/renamed.GEN"), yx5200Rom);
    const QByteArray numberedAudio(12000, 'N');
    for (const auto* name : {"01.mp3", "50.mp3", "7.mp3", "0099.mp3", "2999.mp3"})
        put(directory.filePath(QStringLiteral("numbered/") + name), numberedAudio);
    for (const auto* name : {"00.mp3", "3000.mp3", "00001.mp3", "music.mp3", "12.MP3", "13.mp3.bak"})
        put(directory.filePath(QStringLiteral("numbered/") + name), QByteArray(100, 'X'));
    put(directory.filePath("numbered/nested/02.mp3"), QByteArray(100, 'X'));
    // QFile::link creates a Shell Link on Windows. It needs the .lnk suffix;
    // naming its binary shortcut payload .mp3 creates an ordinary (invalid)
    // audio file, not a filesystem link, so NoSymLinks cannot exclude it.
#ifdef Q_OS_WIN
    const auto linkPath=directory.filePath("numbered/11.mp3.lnk");
#else
    const auto linkPath=directory.filePath("numbered/11.mp3");
#endif
    check(QFile::link(directory.filePath("media/track.bin"),linkPath) &&
          QFileInfo(linkPath).isSymLink(), "numbered soundtrack symlink fixture");
    auto numbered = NetFileTransfer::prepare(directory.filePath("numbered/renamed.GEN"), {}, &error);
    check(bool(numbered) && numbered->manifest.files.size() == 6,
          "structural YX5200 ROM includes only supported adjacent numbered tracks");
    check(numbered->manifest.entry == "game.gen", "GEN transfer preserves supported ROM extension");
    const QByteArray numberedManifest = numbered->manifest.id;
    const QString numberedPath = transfer(std::move(*numbered), directory.filePath("downloads"));
    QFile downloadedTrack(QFileInfo(numberedPath).absolutePath() + "/01.mp3");
    check(downloadedTrack.open(QIODevice::ReadOnly) && downloadedTrack.readAll() == numberedAudio,
          "received numbered track remains beside ROM with original padding and bytes");
    auto nearMiss = yx5200Rom;
    nearMiss[0x405] = char(0xf0); // An ordinary cartridge register, not the YX5200 UART.
    const QString basePath = directory.filePath("numbered/Death & Lead.gen");
    put(basePath, nearMiss);
    auto ordinaryCart = NetFileTransfer::prepare(basePath, {}, &error);
    check(bool(ordinaryCart) && ordinaryCart->manifest.files.size() == 1,
          "game filename never enables unrelated numbered soundtrack transfer");
    put(directory.filePath("numbered/Death & Lead.ips"), "PATCHEOF");
    auto patched = NetFileTransfer::prepare(basePath, {}, &error, nullptr, yx5200Rom);
    check(bool(patched) && patched->manifest.id == numberedManifest,
          "effective ROM enables numbered tracks and matches an equivalent local ROM");
    check(patched->sources.front().path.isEmpty() && patched->sources.front().contents == yx5200Rom,
          "effective ROM originates in memory");
    const QString patchedPath = transfer(std::move(*patched), directory.filePath("patched"), yx5200Rom);
    const QDir patchedDirectory(QFileInfo(patchedPath).absolutePath());
    check(patchedDirectory.entryList({"*.ips", "*.bps"}, QDir::Files).isEmpty(),
          "patch sidecars stay out of the download");
    auto swapped = yx5200Rom;
    for (qsizetype byte = 0; byte < swapped.size(); byte += 2)
        std::swap(swapped[byte], swapped[byte + 1]);
    put(directory.filePath("numbered/swapped.bin"), swapped);
    auto swappedTransfer = NetFileTransfer::prepare(directory.filePath("numbered/swapped.bin"), {}, &error);
    check(bool(swappedTransfer) && swappedTransfer->manifest.files.size() == 6,
          "word-swapped YX5200 ROM includes numbered tracks");
    QByteArray smd(yx5200Rom.size() + 512, '\0');
    for (qsizetype block = 0; block < yx5200Rom.size(); block += 0x4000) {
        for (qsizetype byte = 0; byte < 0x2000; ++byte) {
            smd[512 + block + byte] = yx5200Rom[block + byte * 2 + 1];
            smd[512 + block + 0x2000 + byte] = yx5200Rom[block + byte * 2];
        }
    }
    put(directory.filePath("numbered/interleaved.smd"), smd);
    auto smdTransfer = NetFileTransfer::prepare(directory.filePath("numbered/interleaved.smd"), {}, &error);
    check(bool(smdTransfer) && smdTransfer->manifest.files.size() == 6,
          "SMD YX5200 ROM includes numbered tracks");

    const QString archivePath = directory.filePath("numbered/anonymous.ZIP");
    put(archivePath, storedRomArchive("nested/anonymous.GEN", yx5200Rom));
    const auto archiveEntries = RomArchive::list(archivePath, &error);
    check(archiveEntries.size() == 1, "list generated nested GEN archive");
    auto archived = NetFileTransfer::prepare(archivePath, archiveEntries.front(), &error);
    check(bool(archived) && archived->manifest.files.size() == 6 &&
          archived->manifest.entry == "game.gen",
          "archived YX5200 ROM includes numbered tracks adjacent to archive");
    check(archived->sources.front().contents == yx5200Rom,
          "archive transfer preserves canonical ROM bytes");
    auto patchedArchive = NetFileTransfer::prepare(archivePath, archiveEntries.front(),
                                                   &error, nullptr, nearMiss);
    check(bool(patchedArchive) && patchedArchive->manifest.id == ordinaryCart->manifest.id &&
          patchedArchive->sources.front().contents == nearMiss,
          "effective archive ROM uses the selected extension and disables absent soundtrack hardware");

    put(directory.filePath("media/escape.cue"),
        "FILE \"../outside.bin\" BINARY\nTRACK 01 MODE1/2352\n");
    check(!NetFileTransfer::prepare(directory.filePath("media/escape.cue"), {}, &error),
          "reject outside reference");
    put(directory.filePath("media/malformed.cue"),
        "FILE \"track.bin\"\nTRACK 01 MODE1/2352\n");
    check(!NetFileTransfer::prepare(directory.filePath("media/malformed.cue"), {}, &error),
          "reject unparsed FILE line");
#ifdef Q_OS_WIN
    const QString linkedTrack=QStringLiteral("link.bin.lnk");
#else
    const QString linkedTrack=QStringLiteral("link.bin");
#endif
    const auto linkedPath=directory.filePath("media/"+linkedTrack);
    check(QFile::link(directory.filePath("media/track.bin"),linkedPath) &&
          QFileInfo(linkedPath).isSymLink(), "create symlink fixture");
    put(directory.filePath("media/symlink.cue"),
        "FILE \""+linkedTrack.toUtf8()+"\" BINARY\nTRACK 01 MODE1/2352\n");
    check(!NetFileTransfer::prepare(directory.filePath("media/symlink.cue"), {}, &error),
          "reject symlink media");

    const QString scope = "0123456789abcdef0123456789abcdef";
    check(root.mkpath("netplay/sessions/" + scope + "/saves") &&
          root.mkpath("netplay/sessions/" + scope + "/states") &&
          root.mkpath("saves") && root.mkpath("states"), "legacy scope fixture");
    put(directory.filePath("netplay/sessions/" + scope + "/saves/game.srm"), "old-save");
    put(directory.filePath("saves/game.srm"), "ordinary-save");
    put(directory.filePath("netplay/sessions/" + scope + "/states/game.slot0.krs"), "old-state");
    NetFileTransfer::TemporaryArea::migrateLegacySessions(directory.path());
    QFile ordinary(directory.filePath("saves/game.srm"));
    check(ordinary.open(QIODevice::ReadOnly) && ordinary.readAll() == "ordinary-save",
          "ordinary save not overwritten");
    QFile moved(directory.filePath("saves/game.netplay-" + scope + ".srm"));
    check(moved.open(QIODevice::ReadOnly) && moved.readAll() == "old-save",
          "legacy collision retained under stable name");
    check(QFileInfo::exists(directory.filePath("states/game.slot0.krs")),
          "legacy state copied");
    NetFileTransfer::TemporaryArea::migrateLegacySessions(directory.path());
    check(!QFileInfo::exists(directory.filePath(
          "saves/game.netplay-" + scope + "-1.srm")), "legacy migration idempotent");
    check(QFileInfo::exists(directory.filePath(
          "netplay/sessions/" + scope + "/saves/game.srm")), "legacy source untouched");
    std::puts("net file tests passed");
}
