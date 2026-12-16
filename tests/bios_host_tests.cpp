#include "core/LibretroHost.h"
#include "core/Sega32xBios.h"
#include "core/MegaDriveBios.h"
#include "core/SegaCdBios.h"
#include "core/DataFolders.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonObject>
#include <QLibrary>
#include <QTemporaryDir>
#include <QCryptographicHash>

#include <array>
#include <cstdio>
#include <stdexcept>

namespace {

void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void writeFile(const QString& path, const QByteArray& bytes) {
    QFile file(path);
    require(file.open(QIODevice::WriteOnly | QIODevice::NewOnly), "cannot create generated ROM");
    require(file.write(bytes) == bytes.size(), "cannot write generated ROM");
}

// Original, synthetic disc header: sufficient for the real core to mount,
// without any copied security or game code.
QByteArray makeDisc() {
    QByteArray bytes(150 * 2048, char(0));
    bytes.replace(0, 14, "SEGADISCSYSTEM");
    bytes[0x20b] = char(0); // NTSC-U
    return bytes;
}

// Minimal original 68000 cartridge, attached to real 32X hardware by option.
QByteArray makeCartridge() {
    QByteArray bytes(65536, char(0xff));
    bytes[0] = char(0x00); bytes[1] = char(0xff);
    bytes[2] = char(0xf0); bytes[3] = char(0x00);
    bytes[4] = char(0x00); bytes[5] = char(0x00);
    bytes[6] = char(0x02); bytes[7] = char(0x00);
    bytes.replace(0x100, 16, "SEGA GENESIS    ");
    bytes.replace(0x120, 16, "KR BIOS PROBE   ");
    bytes.replace(0x150, 16, "KR BIOS PROBE   ");
    bytes[0x1f0] = 'U';
    bytes[0x200] = char(0x60); bytes[0x201] = char(0xfe); // BRA.S *
    return bytes;
}

struct BiosFile {
    const char* canonical;
    const char* renamed;
    const char* alternateSource;
};

constexpr std::array<BiosFile, 4> biosFiles{{
    {"bios_CD_U.bin", "renamed_sega_cd_us.rom", "us_scd1_9210.bin"},
    {"32X_G_BIOS.BIN", "renamed_32x_m68k.rom", nullptr},
    {"32X_M_BIOS.BIN", "renamed_32x_master.rom", nullptr},
    {"32X_S_BIOS.BIN", "renamed_32x_slave.rom", nullptr},
}};

QString sourceFile(const QDir& directory, const BiosFile& file) {
    const QString canonical = directory.filePath(QString::fromLatin1(file.canonical));
    if (QFileInfo(canonical).isFile()) return canonical;
    if (file.alternateSource) {
        const QString alternate = directory.filePath(QString::fromLatin1(file.alternateSource));
        if (QFileInfo(alternate).isFile()) return alternate;
    }
    return {};
}

bool hasBiosSet(const QString& path) {
    const QDir directory(path);
    if (!directory.exists()) return false;
    for (const auto& file : biosFiles)
        if (sourceFile(directory, file).isEmpty()) return false;
    return true;
}

QString findBiosSource(int argc, char** argv) {
    if (argc >= 3) return QString::fromLocal8Bit(argv[2]);
    const QStringList localSources{
        QStringLiteral("/mnt/d/emulation/Sega Mega Drive/emu/KegaRefusion/testbuild/data/bios"),
        QStringLiteral("D:/emulation/Sega Mega Drive/emu/KegaRefusion/testbuild/data/bios"),
        QStringLiteral("/mnt/d/emulation/Sega Mega Drive/emu/Fusion364/Bios"),
        QStringLiteral("D:/emulation/Sega Mega Drive/emu/Fusion364/Bios")
    };
    for (const auto& candidate : localSources)
        if (hasBiosSet(candidate)) return candidate;
    throw std::runtime_error("local original BIOS set unavailable; pass BIOS_DIRECTORY");
}

void copyBios(const QString& sourcePath, const QString& biosPath) {
    require(QDir().mkpath(biosPath), "cannot create isolated BIOS directory");
    const QDir source(sourcePath), destination(biosPath);
    for (const auto& file : biosFiles) {
        const QString original = sourceFile(source, file);
        require(!original.isEmpty(), "source lacks an original CD or 32X BIOS");
        require(QFile::copy(original, destination.filePath(QString::fromLatin1(file.canonical))),
                "cannot copy original BIOS into isolated temporary directory");
    }
    QString error;
    require(SegaCdBios::validate(QFileInfo(biosPath).absolutePath(), 2, error),
            "copied NTSC-U CD BIOS was not recognized");
    require(Sega32xBios::validate(QFileInfo(biosPath).absolutePath(), error),
            "copied 32X BIOS set was not recognized");
}

void renameBios(const QString& biosPath) {
    const QDir directory(biosPath);
    for (const auto& file : biosFiles)
        require(QFile::rename(directory.filePath(QString::fromLatin1(file.canonical)),
                              directory.filePath(QString::fromLatin1(file.renamed))),
                "cannot rename isolated BIOS image");
}

void requireOnlyRenamedBios(const QString& biosPath) {
    const QDir directory(biosPath);
    for (const auto& file : biosFiles) {
        require(!QFileInfo::exists(directory.filePath(QString::fromLatin1(file.canonical))),
                "core created a canonical BIOS copy");
        require(QFileInfo(directory.filePath(QString::fromLatin1(file.renamed))).isFile(),
                "renamed BIOS image disappeared");
    }
    require(directory.entryList(QDir::Files | QDir::NoDotAndDotDot).size() == int(biosFiles.size()),
            "core added an unexpected BIOS file");
}

void requireFrame(LibretroHost& host) {
    host.runFrame();
    require(!host.frame().isNull(), "real core did not produce a video frame");
    require(host.audio().size() % 4 == 0, "real core produced incomplete stereo PCM");
}

struct Identity {
    QByteArray game;
    QByteArray core;
    QJsonObject bios;
};

Identity snapshot(const LibretroHost& host) {
    const Identity identity{host.movieGameIdentity(), host.movieCoreIdentity(),
                            host.movieConfiguration().value(QStringLiteral("bios")).toObject()};
    require(identity.game.size() == 32 && identity.core.size() == 32,
            "loaded core has no stable game/core identity");
    return identity;
}

void sameIdentity(const Identity& actual, const Identity& expected) {
    require(actual.game == expected.game, "renaming BIOS changed the game identity");
    require(actual.core == expected.core, "renaming BIOS changed the core identity");
    require(actual.bios == expected.bios, "renaming BIOS changed recording BIOS fingerprints");
}

void verifyMdBoot(const QString& corePath, const QString& source, const QString& data,
                  const QString& bios, const QString& cart) {
    using namespace MegaDriveBios;
    QString error;
    QFile original(source);
    require(original.open(QIODevice::ReadOnly), "missing Genesis OS fixture");
    const auto bytes = original.read(2048);
    require(bytes.size() == 2048 && QDir().mkpath(bios), "invalid MD BIOS fixture");
    const auto installed = QDir(bios).filePath(QLatin1String(fileName));
    auto damaged = bytes;
    damaged[0x208] ^= 1;
    writeFile(installed, damaged);
    LibretroHost host(corePath, data);
    auto pc = [&] {
        kr_debug_cpu cpu{};
        require(host.inspectionRegisters(0, KR_DEBUG_M68K, cpu), "unavailable 68K registers");
        return cpu.pc;
    };
    require(host.load(cart,error) && pc() == 0x200 && snapshot(host).bios.isEmpty(),
            "invalid BIOS prevented direct boot");
    const auto direct = host.movieConfiguration();
    requireFrame(host);
    require(host.saveState(0,error), "direct boot quick save failed");
    QTemporaryDir imported;
    require(imported.isValid(), "no BIOS fixture directory");
    writeFile(imported.filePath("renamed.rom"), bytes + QByteArray(14336,0));
    require(importDirectory(imported.path(),data,error).isEmpty() && !error.isEmpty() &&
            find(bios).bytes.isEmpty(), "import overwrote an unknown file");
    require(QFile::remove(installed) && host.hardReset(error) && pc()==0x200, "missing BIOS blocked reset");
    require(importDirectory(imported.path(),data,error).size()==1 && find(bios).bytes==bytes,
            "padded BIOS import failed");
    require(snapshot(host).bios.isEmpty(), "import changed running session");
    require(host.hardReset(error) && pc()==0x202, "power cycle did not start Genesis OS");
    auto config = host.movieConfiguration();
    require(host.loadState(0,error) && pc()==0x200, "direct quick state rejected after BIOS import");
    require(host.hardReset(error) && pc()==0x202, "cannot re-enter BIOS");
    require(host.saveState(1,error), "cannot save an active boot ROM");
    require(snapshot(host).bios.value(QLatin1String(fileName)).toString()==QLatin1String(sha256),
            "recording lacks actual MD BIOS");
    for (int n=0;n<12;++n) requireFrame(host);
    const auto state = host.captureMovieState();
    const auto rewind = host.captureRewindState();
    require(host.saveState(2,error) && !state.isEmpty() && !rewind.isEmpty(), "no state during Genesis OS");
    auto finishBoot = [&] {
        for (int n=0;n<260 && pc()!=0x200;++n) host.runFrame(false,false);
        require(pc()==0x200, "TMSS did not hand off to cartridge");
    };
    finishBoot();
    require(host.restoreMovieState(state,error), "cannot restore Genesis OS state");
    finishBoot();
    require(host.loadState(1,error) && pc()==0x202, "quick load failed to restore BIOS mapping");
    require(host.restoreRewindState(rewind), "rewind failed during BIOS");
    finishBoot();
    require(host.loadState(2,error), "quick load failed during license screen");
    finishBoot();
    require(host.saveState(3,error), "cannot save after TMSS");
    require(selection(data).isEmpty() && images(bios).contains(QLatin1String(fileName)), "automatic BIOS selection missing");
    require(MegaDriveBios::select(data,disabled,error) && selection(data)==disabled, "cannot disable TMSS");
    require(!snapshot(host).bios.isEmpty() && host.movieConfiguration(true).value("bios").toObject().isEmpty(),
            "pending BIOS choice changed the live session or was ignored for a new movie");
    require(host.hardReset(error) && pc()==0x200 && snapshot(host).bios.isEmpty(), "None still started Genesis OS");
    require(host.prepareMovie(config,error) && pc()==0x202, "None overrode the recorded TMSS boot");
    require(host.restoreMovieConfiguration(error), "cannot leave BIOS playback");
    require(MegaDriveBios::select(data,QLatin1String(fileName),error) &&
            selection(data)==QLatin1String(fileName) && host.movieConfiguration(true).value("bios")==config.value("bios"),
            "explicit BIOS selection missing from power-on configuration");
    require(host.hardReset(error) && pc()==0x202, "explicit BIOS selection ignored");
    finishBoot();
    host.reset();
    require(pc()==0x200, "soft reset re-entered TMSS");
    require(host.prepareMovie(direct,error) && pc()==0x200, "direct-boot recording gained a BIOS");
    require(host.restoreMovieConfiguration(error) && host.prepareMovie(config,error) && pc()==0x202,
            "BIOS recording could not reproduce boot");
    require(host.restoreMovieConfiguration(error), "movie configuration was not restored");
    host.setExpansionDevices(ExpansionMode::Auto,ExpansionMode::Connected);
    require(host.hardReset(error) && !snapshot(host).bios.contains(QLatin1String(fileName)) &&
            snapshot(host).bios.size()==3, "32X boot included standalone TMSS");
    host.setExpansionDevices(ExpansionMode::Auto,ExpansionMode::Auto);
    require(QFile::rename(installed,QDir(bios).filePath("Genesis_OS_ROM.bin")) &&
            host.hardReset(error) && pc()==0x200, "missing explicit BIOS silently replaced");
    require(!MegaDriveBios::select(data,QLatin1String(fileName),error) && !error.isEmpty(),
            "unavailable BIOS accepted");
    require(MegaDriveBios::select(data,{},error) && selection(data).isEmpty() &&
            host.hardReset(error) && pc()==0x202, "renamed BIOS not detected on Automatic");
    require(QFile::remove(QDir(bios).filePath("Genesis_OS_ROM.bin")), "cannot remove test BIOS");
    require(!host.prepareMovie(config,error) && error.contains("BIOS"), "missing recording BIOS was ignored");
    config.insert("networkCompatibility", QString::fromLatin1(host.networkCompatibility().toHex()));
    require(!host.prepareNetwork(config,error) && error.contains("BIOS"), "missing netplay BIOS was ignored");
    require(host.hardReset(error) && pc()==0x200, "removed BIOS remained enabled");
    require(!host.loadState(1,error) && pc()==0x200, "boot state accepted without BIOS or changed live game");
    require(host.loadState(3,error) && pc()==0x200, "post-boot state failed without BIOS");
    requireFrame(host);
    require(pc()==0x200, "post-boot state did not resume");
}

Identity exerciseCd(const QString& corePath, const QString& dataPath, const QString& discPath, bool restoreExisting) {
    LibretroHost host(corePath, dataPath);
    QString error;
    if (!host.load(discPath, error)) throw std::runtime_error((QStringLiteral("CD load: ") + error).toStdString());
    require(host.isCd(), "generated disc did not select Sega CD hardware");
    requireFrame(host);
    const Identity beforeReset = snapshot(host);
    require(beforeReset.bios.value(QStringLiteral("bios_CD_U.bin")).toString().size() == 64,
            "active CD BIOS was not fingerprinted");
    if (!host.hardReset(error)) throw std::runtime_error((QStringLiteral("CD hard reset: ") + error).toStdString());
    require(host.isCd(), "CD hardware disappeared on hard reset");
    requireFrame(host);
    sameIdentity(snapshot(host), beforeReset);
    // A quick state includes the CD BIOS-dependent romHash, not movieGameIdentity.
    if (restoreExisting) {
        if (!host.loadState(0, error))
            throw std::runtime_error((QStringLiteral("CD state after BIOS rename: ") + error).toStdString());
    } else if (!host.saveState(0, error)) {
        throw std::runtime_error((QStringLiteral("CD baseline state: ") + error).toStdString());
    }
    return beforeReset;
}

Identity exercise32x(const QString& corePath, const QString& dataPath, const QString& cartridgePath, bool restoreExisting) {
    LibretroHost host(corePath, dataPath);
    host.setExpansionDevices(ExpansionMode::Auto, ExpansionMode::Connected);
    QString error;
    if (!host.load(cartridgePath, error))
        throw std::runtime_error((QStringLiteral("32X cartridge load: ") + error).toStdString());
    QLibrary core(corePath);
    using GetFeatures = unsigned (*)();
    const auto features = reinterpret_cast<GetFeatures>(core.resolve("retro_kegarefusion_core_features"));
    require(features && (features() & 2u), "real 32X hardware was not active");
    requireFrame(host);
    const Identity beforeReset = snapshot(host);
    for (const auto& file : biosFiles)
        if (QString::fromLatin1(file.canonical).startsWith(QStringLiteral("32X_")))
            require(beforeReset.bios.value(QString::fromLatin1(file.canonical)).toString().size() == 64,
                    "active 32X BIOS piece was not fingerprinted");
    if (!host.hardReset(error)) throw std::runtime_error((QStringLiteral("32X hard reset: ") + error).toStdString());
    require(features() & 2u, "32X hardware disappeared on hard reset");
    requireFrame(host);
    sameIdentity(snapshot(host), beforeReset);
    if (restoreExisting) {
        if (!host.loadState(0, error))
            throw std::runtime_error((QStringLiteral("32X state after BIOS rename: ") + error).toStdString());
    } else if (!host.saveState(0, error)) {
        throw std::runtime_error((QStringLiteral("32X baseline state: ") + error).toStdString());
    }
    return beforeReset;
}

void verifyMixedBiosGuards(const QString& corePath, const QString& dataPath,
                           const QString& cartridgePath, const QString& biosPath,
                           const QString& biosSource) {
    QJsonObject originalConfig;
    QByteArray networkIdentity;
    {
        LibretroHost original(corePath, dataPath);
        original.setExpansionDevices(ExpansionMode::Auto, ExpansionMode::Connected);
        QString error;
        require(original.load(cartridgePath, error), "cannot load 32X with original BIOS");
        originalConfig = original.movieConfiguration();
        networkIdentity = original.networkCompatibility();
        require(networkIdentity.size() == 32, "real core lacks network compatibility");
    }
    require(QFile::remove(QDir(biosPath).filePath(QStringLiteral("renamed_32x_master.rom"))),
            "cannot isolate a missing Master SH2 BIOS");
    LibretroHost mixed(corePath, dataPath);
    mixed.setExpansionDevices(ExpansionMode::Auto, ExpansionMode::Connected);
    QString error;
    require(mixed.load(cartridgePath, error), "mixed original/built-in 32X BIOS failed to load");
    const auto mixedConfig = mixed.movieConfiguration();
    const auto bios = mixedConfig.value(QStringLiteral("bios")).toObject();
    require(bios.value(QStringLiteral("32X_G_BIOS.BIN")).toString().size() == 64,
            "original 68000 BIOS fingerprint disappeared");
    require(bios.value(QStringLiteral("32X_M_BIOS.BIN")).toString() ==
                QStringLiteral("builtin-32x-m-v2"),
            "built-in Master SH2 BIOS lacks a role-specific identity");
    require(bios.value(QStringLiteral("32X_S_BIOS.BIN")).toString().size() == 64,
            "original Slave SH2 BIOS fingerprint disappeared");
    require(!mixed.prepareMovie(originalConfig, error) && error.contains(QStringLiteral("BIOS")),
            "recording accepted different 32X BIOS");
    auto originalNetwork = originalConfig;
    originalNetwork.insert(QStringLiteral("networkCompatibility"),
                           QString::fromLatin1(networkIdentity.toHex()));
    error.clear();
    require(!mixed.prepareNetwork(originalNetwork, error) && error.contains(QStringLiteral("BIOS")),
            "netplay accepted different 32X BIOS");
    auto oldMissing = mixedConfig;
    auto oldBios = bios;
    oldBios.insert(QStringLiteral("32X_M_BIOS.BIN"), QStringLiteral("missing"));
    oldMissing.insert(QStringLiteral("bios"), oldBios);
    error.clear();
    require(!mixed.prepareMovie(oldMissing, error) && error.contains(QStringLiteral("BIOS")),
            "recording treated legacy missing as built-in 32X BIOS");
    oldMissing.insert(QStringLiteral("networkCompatibility"),
                      QString::fromLatin1(networkIdentity.toHex()));
    error.clear();
    require(!mixed.prepareNetwork(oldMissing, error) && error.contains(QStringLiteral("BIOS")),
            "netplay treated legacy missing as built-in 32X BIOS");
    error.clear();
    require(mixed.prepareMovie(mixedConfig, error),
            "matching mixed 32X BIOS configuration was rejected");
    require(mixed.restoreMovieConfiguration(error), "cannot end matching recording setup");

    // An import changes the next power cycle, not the BIOS executing now.
    const auto originalMaster = sourceFile(QDir(biosSource), biosFiles[2]);
    require(!originalMaster.isEmpty(), "original Master SH2 BIOS source disappeared");
    const auto installedMaster = QDir(biosPath).filePath(QStringLiteral("32X_M_BIOS.BIN"));
    require(QFile::copy(originalMaster, installedMaster), "cannot import Master SH2 BIOS");
    require(mixed.movieConfiguration().value(QStringLiteral("bios")).toObject() == bios,
            "import changed the running built-in BIOS identity");
    error.clear();
    require(!mixed.prepareMovie(mixedConfig, error) && error.contains(QStringLiteral("BIOS")),
            "recording ignored the imported BIOS on its next power cycle");
    auto mixedNetwork = mixedConfig;
    mixedNetwork.insert(QStringLiteral("networkCompatibility"),
                        QString::fromLatin1(networkIdentity.toHex()));
    error.clear();
    require(!mixed.prepareNetwork(mixedNetwork, error) && error.contains(QStringLiteral("BIOS")),
            "netplay ignored the imported BIOS on its next power cycle");

    error.clear();
    require(mixed.hardReset(error), "cannot power cycle into imported Master SH2 BIOS");
    const auto originalMasterConfig = mixed.movieConfiguration();
    require(originalMasterConfig.value(QStringLiteral("bios")).toObject()
                .value(QStringLiteral("32X_M_BIOS.BIN")).toString().size() == 64,
            "power cycle did not select imported Master SH2 BIOS");
    require(QFile::remove(installedMaster), "cannot remove imported Master SH2 BIOS");
    require(mixed.movieConfiguration().value(QStringLiteral("bios")).toObject()
                .value(QStringLiteral("32X_M_BIOS.BIN")).toString().size() == 64,
            "removal changed the running original BIOS identity");
    error.clear();
    require(!mixed.prepareMovie(originalMasterConfig, error) && error.contains(QStringLiteral("BIOS")),
            "recording ignored the removed BIOS on its next power cycle");
}

void verifyConfiguredBios(const QString& corePath, const QString& source, const QString& discPath,
                          const QString& cartridgePath) {
    QTemporaryDir temp;
    require(temp.isValid(),"cannot create configured host BIOS test directory");
    const QString data=temp.filePath("data"),
        first=temp.filePath(QStringLiteral("first/")+QString(110,QLatin1Char('a'))+'/'+QString(110,QLatin1Char('b'))+QStringLiteral("/\u0441\u0435\u0433\u0430/bios")),
        second=temp.filePath("second/bios");
    require(first.toUtf8().size()>256,"long BIOS path fixture is too short");
    copyBios(source,data+"/bios"); // A valid default set must never mask an empty override.
    copyBios(source,first);
    renameBios(first);
    QString error;
    require(DataFolders::save(data,{{QStringLiteral("bios"),first}},error),qPrintable(error));
    LibretroHost host(corePath,data);
    require(host.load(discPath,error),qPrintable(error));
    requireFrame(host);
    const auto original=snapshot(host);
    require(DataFolders::save(data,{{QStringLiteral("bios"),second}},error),qPrintable(error));
    require(host.hardReset(error),qPrintable(error));
    requireFrame(host);
    sameIdentity(snapshot(host),original);
    require(host.dataFolder("bios")==first,"power cycle changed the loaded BIOS folder");
    require(!host.load(discPath,error) && host.loaded(),"empty BIOS override fell back to default or unloaded running game");
    require(host.hardReset(error),qPrintable(error));
    copyBios(source,second);
    renameBios(second);
    require(host.load(discPath,error),qPrintable(error));
    requireFrame(host);
    require(host.dataFolder("bios")==second,"next game did not adopt selected BIOS folder");
    sameIdentity(snapshot(host),original);
    requireOnlyRenamedBios(first);
    requireOnlyRenamedBios(second);

    host.unload();
    host.setExpansionDevices(ExpansionMode::Auto, ExpansionMode::Connected);
    require(host.load(cartridgePath,error),qPrintable(error)); // Short folder baseline.
    const auto original32x=host.captureMovieState();
    const auto identity32x=snapshot(host);
    require(!original32x.isEmpty(),"cannot snapshot original 32X BIOS state");
    require(DataFolders::save(data,{{QStringLiteral("bios"),first}},error),qPrintable(error));
    require(host.load(cartridgePath,error),qPrintable(error));
    // The native decoder independently checks original/built-in BIOS identity.
    require(host.restoreMovieState(original32x,error),"long BIOS path silently selected built-in 32X firmware");
    requireFrame(host);
    sameIdentity(snapshot(host),identity32x);
    require(host.hardReset(error) && host.restoreMovieState(original32x,error),qPrintable(error));
}

void verifyCdChoices(const QString& corePath, const QString& collection, const QString& discPath) {
    QTemporaryDir temp;
    QString error;
    require(temp.isValid(), "CD choice test directory");
    require(DataFolders::save(temp.path(),{{"bios",collection}},error),qPrintable(error));
    const auto images=SegaCdBios::images(collection);
    require(!images.isEmpty(),"no recognized images in collection");
    int checked=0;
    for (const auto& image:images) {
        require(SegaCdBios::select(temp.path(),image.region,QDir(collection).relativeFilePath(image.path),error),qPrintable(error));
        LibretroHost host(corePath,temp.path());
        require(host.setRegion(image.region,error),qPrintable(error));
        require(host.load(discPath,error),qPrintable(error));
        for(int frame=0;frame<180;++frame)requireFrame(host);
        QFile file(image.path);require(file.open(QIODevice::ReadOnly),"read selected BIOS fingerprint");
        const auto expected=QString::fromLatin1(QCryptographicHash::hash(file.readAll(),QCryptographicHash::Sha256).toHex());
        const QString role=QStringLiteral("bios_CD_%1.bin").arg(image.region==1?'J':image.region==2?'U':'E');
        require(snapshot(host).bios.value(role).toString()==expected,"loaded BIOS differs from choice");
        std::printf("CD BIOS boot smoke: region=%d %s\n",image.region,qPrintable(image.label));
        ++checked;
    }
    QVector<SegaCdBios::Image> usa;
    for(const auto& image:images)if(image.region==2)usa.push_back(image);
    require(usa.size()>1,"need two US revisions for pending selection");
    auto choose=[&](int i){return SegaCdBios::select(temp.path(),2,QDir(collection).relativeFilePath(usa[i].path),error);};
    require(choose(0),qPrintable(error));
    LibretroHost host(corePath,temp.path());
    require(host.load(discPath,error),qPrintable(error));requireFrame(host);
    const auto before=snapshot(host);
    int alternate=1;
    for(;alternate<usa.size();++alternate) {
        QFile file(usa[alternate].path);require(file.open(QIODevice::ReadOnly),"read alternate BIOS");
        if(QString::fromLatin1(QCryptographicHash::hash(file.readAll(),QCryptographicHash::Sha256).toHex())!=before.bios.value("bios_CD_U.bin").toString())break;
    }
    require(alternate<usa.size()&&choose(alternate),"different BIOS revision unavailable");
    sameIdentity(snapshot(host),before);
    require(host.hardReset(error,false),qPrintable(error));requireFrame(host);
    sameIdentity(snapshot(host),before); // synchronized/recorded reset preserves active choice
    require(host.hardReset(error),qPrintable(error));requireFrame(host);
    require(snapshot(host).bios!=before.bios,"power reset did not apply pending BIOS choice");
    std::printf("PASS %d CD BIOS boot smokes; deferred choice and power/reset identity\n",checked);
}

} // namespace

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    if (argc < 2 || argc > 4) {
        std::fprintf(stderr, "usage: bios_host_tests CORE [BIOS_DIRECTORY [CD_COLLECTION] | --tmss FILE]\n");
        return 2;
    }
    try {
        QTemporaryDir temp;
        require(temp.isValid(), "cannot create isolated BIOS test directory");
        const QString corePath = QString::fromLocal8Bit(argv[1]);
        const bool mdOnly = argc == 4 && QByteArray(argv[2]) == "--tmss";
        const QString dataPath = temp.filePath(QStringLiteral("data"));
        const QString biosPath = QDir(dataPath).filePath(QStringLiteral("bios"));
        const QString discPath = temp.filePath(QStringLiteral("original_cd.iso"));
        const QString cartridgePath = temp.filePath(QStringLiteral("original_cart.md"));
        writeFile(discPath, makeDisc());
        writeFile(cartridgePath, makeCartridge());
        if (mdOnly) {
            verifyMdBoot(corePath, QString::fromLocal8Bit(argv[3]), dataPath, biosPath, cartridgePath);
            std::puts("Mega Drive TMSS import, reset, state, movie, network and 32X isolation passed");
            return 0;
        }
        const QString source = findBiosSource(argc, argv);
        copyBios(source, biosPath);
        const Identity canonicalCd = exerciseCd(corePath, dataPath, discPath, false);
        const Identity canonical32x = exercise32x(corePath, dataPath, cartridgePath, false);

        renameBios(biosPath);
        requireOnlyRenamedBios(biosPath);
        sameIdentity(exerciseCd(corePath, dataPath, discPath, true), canonicalCd);
        requireOnlyRenamedBios(biosPath);
        sameIdentity(exercise32x(corePath, dataPath, cartridgePath, true), canonical32x);
        requireOnlyRenamedBios(biosPath);
        verifyMixedBiosGuards(corePath, dataPath, cartridgePath, biosPath, source);
        verifyConfiguredBios(corePath, source, discPath, cartridgePath);
        if(argc==4)verifyCdChoices(corePath,QString::fromLocal8Bit(argv[3]),discPath);
        std::puts("Real-core CD and 32X BIOS loads, hard resets, quick-state compatibility, identities and no-copy rename passed");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "FAIL: %s\n", error.what());
        return 1;
    }
}


