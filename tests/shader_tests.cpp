#include "ui/ShaderPipeline.h"
#include "ui/BlarggKernel.h"
#include "ui/GameView.h"

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QOpenGLFramebufferObject>
#include <QOpenGLWidget>
#include <QTimer>
#include <QEventLoop>
#include <QSurfaceFormat>
#include <QTemporaryDir>
#include <cstdio>
#include <stdexcept>

namespace {
void require(bool okay, const char* message) { if (!okay) throw std::runtime_error(message); }
void write(const QString& path, const QByteArray& text) {
    QFile file(path);
    require(file.open(QIODevice::WriteOnly), "cannot write shader fixture");
    require(file.write(text) == text.size(), "incomplete shader fixture");
}
QByteArray shader(const QByteArray& fragment) {
    return R"(
#ifdef VERTEX
attribute vec4 VertexCoord;
attribute vec4 TexCoord;
uniform mat4 MVPMatrix;
varying vec2 tc;
void main() { gl_Position = MVPMatrix * VertexCoord; tc = TexCoord.xy; }
#else
uniform sampler2D Texture;
uniform vec2 OutputSize;
varying vec2 tc;
)" + fragment + "\n#endif\n";
}
void parserTests(const QString& directory) {
    QString error;
    ShaderPreset preset;
    require(ShaderPreset::load(QStringLiteral(":/shaders/refusion-dither.glslp"), preset, error), qPrintable(error));
    require(preset.passes.size() == 1 && preset.parameters.size() == 1, "real dither passes/parameters missing");
    require(preset.parameters[0].id == QStringLiteral("DITHER_STRENGTH"), "dither pragma parameter order changed");
    require(!ShaderPreset::load(QStringLiteral("unsupported.slangp"), preset, error) && error.contains("Slang"), "unsupported Slang was accepted");
    const QString bad = directory + QStringLiteral("/bad.glslp");
    write(bad, "shaders=2\nshader0=missing.glsl\nshader1=missing.glsl\n");
    require(!ShaderPreset::load(bad, preset, error), "missing pass was accepted");
    write(bad, "shaders=99\n");
    require(!ShaderPreset::load(bad, preset, error), "unbounded pass count was accepted");
    write(bad, "#reference other.glslp\n");
    require(!ShaderPreset::load(bad, preset, error), "missing preset reference was accepted");
    write(directory + QStringLiteral("/a.glsl"), shader("void main() { gl_FragColor=texture2D(Texture,tc); }"));
    write(bad, "shaders=1\nshader0=a.glsl\ntextures=lookup\nlookup=a.png\n");
    require(ShaderPreset::load(bad, preset, error) && preset.textures.size() == 1 &&
            preset.textures[0].id == QStringLiteral("lookup"), "LUT declaration was lost");
    write(bad, "shaders=1\nshader0=a.glsl\nfloat_framebuffer0=true\nsrgb_framebuffer0=true\nalias0=SOURCE\n");
    require(ShaderPreset::load(bad, preset, error) && preset.passes[0].floating &&
            preset.passes[0].srgb && preset.passes[0].alias == QStringLiteral("SOURCE"),
            "float/sRGB/alias pass options were lost");
    write(bad, "shaders=1\nshader0=a.glsl\nscale0=nan\n");
    require(!ShaderPreset::load(bad, preset, error), "nonfinite framebuffer scale was accepted");
    write(directory + QStringLiteral("/loop.glsl"), "#include \"loop.glsl\"\n");
    require(!ShaderPreset::load(directory + QStringLiteral("/loop.glsl"), preset, error), "recursive include was accepted");
    write(directory + QStringLiteral("/params.glsl"), "#pragma parameter GAIN \"Gain\" 0.5 0.0 1.0 0.1\n" + shader("void main() { gl_FragColor=texture2D(Texture,tc); }"));
    write(bad, "shaders = 1 # comment\nshader0 = \"params.glsl\" # comment\nparameters = GAIN\nGAIN = 0.7\nscale_type0=source\nscale0=1\n");
    require(ShaderPreset::load(bad, preset, error), qPrintable(error));
    require(qAbs(preset.parameters[0].value - .7f) < .0001f, "preset parameter override was lost");
}

QImage render(ShaderPipeline& pipeline, const QImage& image, QSize size, QRect viewport = {},
              const QImage& ownership = {}, quint64 frameCount = 17) {
    if (viewport.isNull()) viewport = QRect(QPoint(), size);
    QOpenGLFramebufferObject target(size);
    require(target.isValid(), "test output FBO unavailable");
    QString error;
    require(pipeline.render(image, target.handle(), size, viewport, frameCount, 1, error, ownership), qPrintable(error));
    return target.toImage();
}
void memoryBudgetTests(const QString& directory) {
    QString error;
    ShaderPreset preset;
    write(directory + QStringLiteral("/budget.glsl"), shader("void main() { gl_FragColor=texture2D(Texture,tc); }"));
    QImage source(16, 8, QImage::Format_RGB32);
    source.fill(QColor(37, 58, 81));
    QByteArray memoryPreset("shaders=8\n");
    for (int i = 0; i < 8; ++i) {
        const QByteArray index = QByteArray::number(i);
        memoryPreset += "shader" + index + "=budget.glsl\nscale_type" + index + "=absolute\nscale" + index + "=2048\n";
    }
    write(directory + QStringLiteral("/memory.glslp"), memoryPreset);
    require(ShaderPreset::load(directory + QStringLiteral("/memory.glslp"), preset, error), qPrintable(error));
    ShaderPipeline bounded;
    require(bounded.initialize(preset, error), qPrintable(error));
    QOpenGLFramebufferObject smallTarget(QSize(16, 8));
    require(smallTarget.isValid(), "memory budget test FBO unavailable");
    require(!bounded.render(source, smallTarget.handle(), QSize(16, 8), QRect(0, 0, 16, 8), 0, 1, error) &&
            error.contains(QStringLiteral("128 MiB")), "aggregate shader memory budget was not enforced before allocation");
}

// H32 and H40 can alternate within a game. Exercise the presentation pass,
// including orientation and resource recreation after returning to the launcher.
void blarggTests() {
    ShaderPreset preset;
    preset.blarggFilter = 2;
    QString error;
    ShaderPipeline pipeline;
    require(pipeline.initialize(preset, error), qPrintable(error));
    for (const int width : {160, 320, 256}) {
        QImage input(width, 5, QImage::Format_RGB32);
        for (int y = 0; y < input.height(); ++y)
            for (int x = 0; x < width; ++x)
                input.setPixel(x, y, qRgb((x*7 + y*31) % 256, (x+y)*13 % 256, (x%3)*112));
        const bool h40 = BlarggKernel::usesH40(width);
        const auto table = BlarggKernel::generate(preset.blarggFilter, h40);
        QImage expected(BlarggKernel::outputWidth(width, h40), input.height(), QImage::Format_RGB32);
        for (int y = 0; y < input.height(); ++y)
            BlarggKernel::filterRow(table.data(), h40,
                reinterpret_cast<const QRgb*>(input.constScanLine(y)), width,
                reinterpret_cast<QRgb*>(expected.scanLine(y)));
        const QImage actual = render(pipeline, input, expected.size()).convertToFormat(QImage::Format_RGB32);
        require(actual == expected, "GPU Blargg samples differ from the reference row");
        if (h40) pipeline.releaseBlarggImages();
    }
}

void gpuTests(const QString& directory) {
    blarggTests();
    QString error;
    ShaderPreset preset;
    // A final shader may draw the cabinet from framebuffer coordinates while
    // sampling the game with texture coordinates. Both must have the right top.
    const QString scenePath = directory + QStringLiteral("/scene.glsl");
    write(scenePath, shader(R"(void main() {
        if (tc.x < 0.5) gl_FragColor = texture2D(Texture, tc);
        else gl_FragColor = gl_FragCoord.y > OutputSize.y * 0.5
            ? vec4(0,1,0,1) : vec4(0,0,1,1);
    })"));
    require(ShaderPreset::load(scenePath, preset, error), qPrintable(error));
    ShaderPipeline scene;
    require(scene.initialize(preset, error), qPrintable(error));
    QImage pattern(8, 8, QImage::Format_RGB32);
    pattern.fill(Qt::black);
    pattern.setPixelColor(1, 1, Qt::red);
    const QImage sceneImage = render(scene, pattern, pattern.size());
    require(sceneImage.pixelColor(1, 1) == Qt::red && sceneImage.pixelColor(1, 6) == Qt::black &&
            sceneImage.pixelColor(6, 1) == Qt::green && sceneImage.pixelColor(6, 6) == Qt::blue,
            "final shader inverted the game texture or its procedural scene");
    // Two noncommuting passes prove real GPU programs execute in preset order.
    write(directory + QStringLiteral("/a.glsl"), shader("void main() { vec4 c=texture2D(Texture,tc); gl_FragColor=vec4(c.b,c.g,c.r,0.25); }"));
    write(directory + QStringLiteral("/b.glsl"), shader("void main() { vec4 c=texture2D(Texture,tc); gl_FragColor=vec4(c.r,c.a,c.b,1.0); }"));
    write(directory + QStringLiteral("/two.glslp"), "shaders=2\nshader0=a.glsl\nscale_type0=source\nscale0=1\nshader1=b.glsl\nscale_type1=viewport\nscale1=1\n");
    require(ShaderPreset::load(directory + QStringLiteral("/two.glslp"), preset, error), qPrintable(error));
    ShaderPipeline pipeline;
    require(pipeline.initialize(preset, error), qPrintable(error));
    QImage source(16, 8, QImage::Format_RGB32);
    source.fill(QColor(29, 79, 137));
    source.setPixelColor(0, 0, QColor(240, 10, 20));
    const QRect viewport(8, 4, 64, 32);
    const QImage result = render(pipeline, source, QSize(80, 40), viewport);
    require(result == render(pipeline, source.convertToFormat(QImage::Format_RGBA8888),
                             QSize(80, 40), viewport),
            "RGB32 BGRA upload differed from the RGBA fallback");
    require(result.pixelColor(0, 0) == QColor(Qt::black) &&
            result.pixelColor(79, 20) == QColor(Qt::black), "GPU game borders are not black");
    const QColor center = result.pixelColor(40, 20);
    require(qAbs(center.red() - 137) <= 1 && qAbs(center.green() - 64) <= 1 &&
            qAbs(center.blue() - 29) <= 1, "multipass order or alpha-tag preservation failed");
    const QColor corner = result.pixelColor(9, 5);
    require(qAbs(corner.red() - 20) <= 1 && qAbs(corner.blue() - 240) <= 1,
            "GPU frame was vertically flipped or channel-swapped");

    require(ShaderPreset::load(QStringLiteral(":/shaders/refusion-dither.glslp"), preset, error), qPrintable(error));
    ShaderPipeline dither;
    require(dither.initialize(preset, error), qPrintable(error));
    require(dither.setParameter(QStringLiteral("DITHER_STRENGTH"), 1.0f), "dither parameter cannot be changed");
    require(!dither.setParameter(QStringLiteral("unknown"), 1.0f), "unknown parameter was accepted");
    QImage stripes(32, 16, QImage::Format_RGB32);
    for (int y = 0; y < stripes.height(); ++y)
        for (int x = 0; x < stripes.width(); ++x)
            stripes.setPixelColor(x, y, x % 2 ? QColor(220, 40, 20) : QColor(20, 40, 220));
    const QImage blended = render(dither, stripes, stripes.size());
    const QColor blend = blended.pixelColor(16, 8);
    require(qAbs(blend.red() - 120) <= 2 && qAbs(blend.green() - 40) <= 1 &&
            qAbs(blend.blue() - 120) <= 2, "dither did not merge detected alternating pixels");
    stripes.fill(QColor(37, 58, 81));
    const QImage flat = render(dither, stripes, QSize(64, 32));
    require(flat.pixelColor(32, 16) == QColor(37, 58, 81), "dither changed a flat, nondithered area");
    // No title-specific fixtures: the same geometry must work in either phase.
    const QColor dark(20, 40, 220), light(220, 40, 20);
    for (int pattern = 0; pattern < 4; ++pattern) {
        QImage tile(16, 16, QImage::Format_RGB32);
        for (int y = 0; y < tile.height(); ++y) {
            for (int x = 0; x < tile.width(); ++x) {
                const bool bright = pattern == 0 ? (x + y) % 2 :
                                    pattern == 1 ? y % 2 :
                                    pattern == 2 ? (x % 2 && y % 2) : (x % 2 || y % 2);
                tile.setPixelColor(x, y, bright ? light : dark);
            }
        }
        const QImage mixed = render(dither, tile, tile.size());
        QImage ownership(tile.size(), QImage::Format_Grayscale8);
        for (int y = 0; y < tile.height(); ++y)
            for (int x = 0; x < tile.width(); ++x)
                ownership.scanLine(y)[x] = tile.pixelColor(x, y) == light;
        require(render(dither, tile, tile.size(), {}, ownership) == mixed,
                "sprite holes no longer blend with the underlying plane");

        const QColor expected = pattern == 2 ? QColor(70, 40, 170) :
                                pattern == 3 ? QColor(170, 40, 70) : QColor(120, 40, 120);
        for (int y = 0; y < tile.height(); ++y)
            for (int x = 0; x < tile.width(); ++x)
                require(mixed.pixelColor(x, y) == expected, "solid pattern did not blend up to its edge");
    }
    // Sparse dots flank a denser field, with a hard contour at its right.
    // Both phases of a sparse row should converge towards its local density.
    QImage ramp(48, 20, QImage::Format_RGB32);
    const QColor base(88, 112, 144), ink(128, 136, 168), outline(12, 20, 24);
    ramp.fill(base);
    for (int y = 0; y < ramp.height(); ++y) {
        for (int x = 0; x < ramp.width(); ++x) {
            if (x >= 40) ramp.setPixelColor(x, y, outline);
            else if ((y == 5 && x % 8 == 0) || (y == 7 && x % 4 == 0) ||
                     (y >= 9 && y < 15 && (x + y) % 2 == 0))
                ramp.setPixelColor(x, y, ink);
        }
    }
    const QImage filteredRamp = render(dither, ramp, ramp.size());
    const int dot = filteredRamp.pixelColor(16, 5).red();
    const int next = filteredRamp.pixelColor(17, 5).red();
    require(dot > base.red() && dot < base.red() + 15 && next > base.red(),
            "sparse dithering did not blend across both phases");
    require(filteredRamp.pixelColor(39, 2) == base &&
            filteredRamp.pixelColor(40, 12) == outline,
            "dither smoothing crossed a hard silhouette");
    // A scrolling striped plane ends at a foreign-color silhouette. Every
    // pixel at that cut should translate exactly when the scene moves by one.
    const auto movingStripes = [&](int shift) {
        QImage scene(38, 18, QImage::Format_RGB32);
        scene.fill(outline);
        for (int y = 0; y < scene.height(); ++y) {
            const int end = 23 - y / 4;
            for (int x = 4; x < end; ++x)
                scene.setPixelColor(x + shift, y, x % 2 ? ink : base);
        }
        return render(dither, scene, scene.size());
    };
    const QImage first = movingStripes(0);
    const QImage moved = movingStripes(1);
    for (int y = 2; y < first.height() - 2; ++y) {
        const int cut = 23 - y / 4;
        for (int x = cut - 3; x <= cut; ++x)
            require(first.pixel(x, y) == moved.pixel(x + 1, y), "stripe edge shimmered after scrolling");
        require(first.pixelColor(cut, y) == outline, "stripe crossed a foreground silhouette");
    }
    require(qAbs(first.pixelColor(21, 6).red() - (ink.red() + base.red()) / 2) <= 1,
            "last striped pixel next to silhouette was left unblended");
    QImage details(35, 19, QImage::Format_RGB32);
    details.fill(dark);
    constexpr const char* digits[] = {"1110111", "0010101", "0110111", "0010101", "1110111"};
    for (int y = 0; y < 5; ++y)
        for (int x = 0; x < 7; ++x)
            if (digits[y][x] == '1') details.setPixelColor(3+x, 5+y, light);
    for (int x = 0; x < details.width(); x += 2)
        details.setPixelColor(x, 14, light);
    const QImage kept = render(dither, details, details.size());
    require(kept.convertToFormat(details.format()) == details, "thin digits or isolated stippling changed");
    // Use the same geometry at the contrast of widely spaced palette shades.
    for (int y = 0; y < details.height(); ++y)
        for (int x = 0; x < details.width(); ++x)
            details.setPixelColor(x, y, details.pixelColor(x, y) == dark ?
                                  QColor(99, 69, 66) : QColor(173, 138, 173));
    require(render(dither, details, details.size()).convertToFormat(details.format()) == details,
            "wider palette steps softened an isolated glyph or dotted line");

    // Window cells have long, closely spaced thin outlines with no third
    // periodic stroke. Their corners, interiors and gaps all stay exact.
    QImage cells(80, 30, QImage::Format_RGB32);
    cells.fill(Qt::black);
    for (int start = 4; start < 64; start += 16) {
        for (int i = 0; i < 14; ++i) {
            for (int edge : {0, 13}) {
                cells.setPixelColor(start + i, 6 + edge, QColor(66, 69, 66));
                cells.setPixelColor(start + edge, 6 + i, QColor(66, 69, 66));
            }
        }
    }
    constexpr const char* stems[] = {"1010111", "1010101", "1110101", "1010101", "1010111"};
    for (int y = 0; y < 5; ++y)
        for (int x = 0; x < 7; ++x)
            if (stems[y][x] == '1') cells.setPixelColor(6+x, 24+y, QColor(239, 138, 66));
    require(render(dither, cells, cells.size()).convertToFormat(cells.format()) == cells,
            "parallel outline edges or adjacent glyph stems were blended as hatching");
    // An asymmetrically placed opaque sprite shares the dark color with the
    // background. RGB alone cannot determine where the checkerboard ends.
    QImage layers(48, 32, QImage::Format_RGB32);
    QImage owners(layers.size(), QImage::Format_Grayscale8);
    for (int y = 0; y < layers.height(); ++y) {
        for (int x = 0; x < layers.width(); ++x) {
            const bool sprite = QRect(17, 4, 18, 11).contains(x, y);
            layers.setPixelColor(x, y, !sprite && (x+y)%2 ? ink : base);
            owners.scanLine(y)[x] = sprite;
        }
    }
    const QImage ordinary = render(dither, layers, layers.size());
    const QImage guided = render(dither, layers, layers.size(), {}, owners);
    require(guided.pixelColor(23, 4) == base && ordinary.pixelColor(23, 4) != base,
            "visible sprite boundary missing or flipped");
    require(render(dither, layers, layers.size(), {}, owners.copy(0,0,8,8)) == ordinary &&
            render(dither, layers, layers.size()) == ordinary, "stale ownership affected a later frame");
    write(directory + QStringLiteral("/alpha.glsl"), shader(
        "void main() { gl_FragColor = vec4(vec3(texture2D(Texture, tc).a), 1.0); }"));
    ShaderPreset alphaPreset;
    require(ShaderPreset::load(directory + QStringLiteral("/alpha.glsl"), alphaPreset, error), qPrintable(error));
    ShaderPipeline external;
    require(external.initialize(alphaPreset, error), qPrintable(error));
    const QImage originalAlpha = render(external, layers, layers.size());
    require(originalAlpha.pixelColor(0, 0) == QColor(Qt::white) &&
            render(external, layers, layers.size(), {}, owners) == originalAlpha,
            "ownership leaked into an external shader's alpha channel");

    memoryBudgetTests(directory);
    write(directory + QStringLiteral("/lut.glsl"), shader("uniform sampler2D LUT; void main() { gl_FragColor=texture2D(LUT,tc); }"));
    require(ShaderPreset::load(directory + QStringLiteral("/lut.glsl"), preset, error), qPrintable(error));
    ShaderPipeline legacySampler;
    require(legacySampler.initialize(preset, error), qPrintable(error));
    require(render(legacySampler, layers, layers.size()).convertToFormat(layers.format()) == layers,
            "undeclared legacy sampler did not sample the current frame");
    write(directory + QStringLiteral("/cube.glsl"), shader(
        "uniform samplerCube Cube; void main() { gl_FragColor=textureCube(Cube,vec3(0.0,0.0,1.0)); }"));
    require(ShaderPreset::load(directory + QStringLiteral("/cube.glsl"), preset, error), qPrintable(error));
    ShaderPipeline unsupported;
    require(!unsupported.initialize(preset, error) && error.contains("sampler"),
            "unsupported sampler type was accepted");
    write(directory + QStringLiteral("/broken.glsl"), shader("void main() { deliberately invalid GLSL; }"));
    require(ShaderPreset::load(directory + QStringLiteral("/broken.glsl"), preset, error), qPrintable(error));
    ShaderPipeline invalid;
    require(!invalid.initialize(preset, error) && !error.isEmpty(), "GLSL compiler failure was hidden");
}


void advancedGpuTests(const QString& directory) {
    QString error;
    ShaderPreset preset;
    const auto load = [&](const QString& file) {
        require(ShaderPreset::load(file, preset, error), qPrintable(error));
    };
    const auto close = [](const QColor& color, int r, int g, int b, const char* message) {
        require(qAbs(color.red() - r) <= 3 && qAbs(color.green() - g) <= 3 &&
                qAbs(color.blue() - b) <= 3, message);
    };
    QImage source(2, 2, QImage::Format_RGB32);
    source.fill(QColor(0, 0, 0));

    // External PNG rows must reach GLSL unchanged: v=0 is its first file row.
    QImage lut(2, 2, QImage::Format_RGBA8888);
    lut.setPixelColor(0, 0, QColor(230, 10, 20));
    lut.setPixelColor(1, 0, QColor(10, 230, 20));
    lut.setPixelColor(0, 1, QColor(20, 30, 230));
    lut.setPixelColor(1, 1, QColor(220, 210, 10));
    require(lut.save(directory + QStringLiteral("/lookup.png")), "cannot write LUT fixture");
    const QString lutShader = directory + QStringLiteral("/lookup.glsl");
    const QString lutPreset = directory + QStringLiteral("/lookup.glslp");
    write(lutPreset, "shaders=1\nshader0=lookup.glsl\ntextures=TEST_LUT\nTEST_LUT=lookup.png\nTEST_LUT_linear=false\n");
    write(lutShader, shader("uniform sampler2D TEST_LUT; void main() { gl_FragColor=texture2D(TEST_LUT,vec2(0.25,0.25)); }"));
    load(lutPreset);
    ShaderPipeline topRow;
    require(topRow.initialize(preset, error), qPrintable(error));
    close(render(topRow, source, source.size()).pixelColor(0, 0), 230, 10, 20,
          "LUT v=0 did not sample the PNG top row");
    write(lutShader, shader("uniform sampler2D TEST_LUT; void main() { gl_FragColor=texture2D(TEST_LUT,vec2(0.25,0.75)); }"));
    load(lutPreset);
    ShaderPipeline bottomRow;
    require(bottomRow.initialize(preset, error), qPrintable(error));
    close(render(bottomRow, source, source.size()).pixelColor(0, 0), 20, 30, 230,
          "LUT v=1 did not sample the PNG bottom row");

    // Values above one must survive the intermediate floating point pass.
    write(directory + QStringLiteral("/wide.glsl"), shader("void main() { gl_FragColor=vec4(1.5,0.25,0.0,1.0); }"));
    write(directory + QStringLiteral("/scale-wide.glsl"), shader("void main() { vec4 c=texture2D(Texture,tc); gl_FragColor=vec4(c.r*0.5,c.g,0.0,1.0); }"));
    const QString widePreset = directory + QStringLiteral("/wide.glslp");
    write(widePreset, "shaders=2\nshader0=wide.glsl\nfloat_framebuffer0=true\nshader1=scale-wide.glsl\n");
    load(widePreset);
    ShaderPipeline wide;
    require(wide.initialize(preset, error), qPrintable(error));
    close(render(wide, source, source.size()).pixelColor(0, 0), 191, 64, 0,
          "floating point pass clipped a value above one");

    // Original frame and pass aliases must bind distinct textures.
    write(directory + QStringLiteral("/cross0.glsl"), shader(
        "void main() { gl_FragColor=vec4(0.2,0.4,0.6,1.0); }"));
    write(directory + QStringLiteral("/cross1.glsl"), shader(
        "uniform sampler2D OrigTexture; uniform sampler2D Pass1Texture; uniform sampler2D BASETexture;"
        " void main() { gl_FragColor=vec4(texture2D(OrigTexture,tc).r,"
        " texture2D(Pass1Texture,tc).g,texture2D(BASETexture,tc).b,1.0); }"));
    const QString crossPreset = directory + QStringLiteral("/cross.glslp");
    write(crossPreset, "shaders=2\nshader0=cross0.glsl\nalias0=BASE\nshader1=cross1.glsl\n");
    load(crossPreset);
    ShaderPipeline cross;
    require(cross.initialize(preset, error), qPrintable(error));
    source.fill(QColor(100, 40, 200));
    close(render(cross, source, source.size()).pixelColor(0, 0), 100, 102, 153,
          "OrigTexture, Pass1Texture or alias bound the wrong pass");

    // A mipmapped 8x8 texture averaged to one pixel is darker than a centre tap.
    QImage sparse(8, 8, QImage::Format_RGB32);
    sparse.fill(Qt::black);
    for (int y = 3; y <= 4; ++y)
        for (int x = 3; x <= 4; ++x) sparse.setPixelColor(x, y, Qt::white);
    write(directory + QStringLiteral("/copy.glsl"), shader(
        "void main() { gl_FragColor=texture2D(Texture,tc); }"));
    write(directory + QStringLiteral("/sample.glsl"), shader(
        "void main() { gl_FragColor=texture2D(Texture,tc); }"));
    const QString mipPreset = directory + QStringLiteral("/mipmap.glslp");
    write(mipPreset, "shaders=2\nshader0=copy.glsl\nscale_type0=source\nscale0=1\n"
                     "shader1=sample.glsl\nscale_type1=absolute\nscale1=1\n"
                     "filter_linear1=true\nmipmap_input1=true\n");
    load(mipPreset);
    ShaderPipeline mipmap;
    require(mipmap.initialize(preset, error), qPrintable(error));
    const int averaged = render(mipmap, sparse, QSize(1, 1)).pixelColor(0, 0).red();
    require(averaged >= 12 && averaged <= 20, "mipmap_input did not sample a downscaled mip level");

    // Low linear values distinguish sRGB storage from ordinary 8-bit storage.
    write(directory + QStringLiteral("/low.glsl"), shader("void main() { gl_FragColor=vec4(0.005,0.0,0.0,1.0); }"));
    write(directory + QStringLiteral("/amplify.glsl"), shader("void main() { float r=texture2D(Texture,tc).r; gl_FragColor=vec4(r*80.0,0.0,0.0,1.0); }"));
    const QString srgbPreset = directory + QStringLiteral("/srgb.glslp");
    write(srgbPreset, "shaders=2\nshader0=low.glsl\nsrgb_framebuffer0=true\nshader1=amplify.glsl\n");
    load(srgbPreset);
    ShaderPipeline srgb;
    require(srgb.initialize(preset, error), qPrintable(error));
    const int low = render(srgb, source, source.size()).pixelColor(0, 0).red();
    require(low >= 90 && low <= 112, "sRGB intermediate failed linear encode/decode");

    // PrevTexture captures the prior source frame, once per frame count.
    write(directory + QStringLiteral("/previous.glsl"), shader(
        "uniform sampler2D PrevTexture; void main() { gl_FragColor=vec4(0.5*texture2D(Texture,tc).rgb+0.5*texture2D(PrevTexture,tc).rgb,1.0); }"));
    load(directory + QStringLiteral("/previous.glsl"));
    ShaderPipeline history;
    require(history.initialize(preset, error), qPrintable(error));
    source.fill(QColor(200, 0, 0));
    close(render(history, source, source.size(), {}, {}, 1).pixelColor(0, 0), 100, 0, 0,
          "unwritten previous frame was not black");
    source.fill(QColor(0, 0, 200));
    const QColor historyFrame = render(history, source, source.size(), {}, {}, 2).pixelColor(0, 0);
    close(historyFrame, 100, 0, 100, "PrevTexture did not contain the previous source");
    require(render(history, source, source.size(), {}, {}, 2).pixelColor(0, 0) == historyFrame,
            "repaint of the same frame advanced history");
    source.fill(QColor(0, 200, 0));
    close(render(history, source, source.size(), {}, {}, 3).pixelColor(0, 0), 0, 100, 100,
          "previous frame advanced by more than one frame");
    history.resetFrameHistory();
    close(render(history, source, source.size(), {}, {}, 4).pixelColor(0, 0), 0, 100, 0,
          "reset did not clear previous frame history");

    // FeedbackTexture is the previous output of the named pass.
    write(directory + QStringLiteral("/feedback.glsl"), shader(
        "uniform sampler2D FeedbackTexture; void main() { gl_FragColor=vec4(0.5*texture2D(Texture,tc).rgb+0.5*texture2D(FeedbackTexture,tc).rgb,1.0); }"));
    const QString feedbackPreset = directory + QStringLiteral("/feedback.glslp");
    write(feedbackPreset, "shaders=1\nshader0=feedback.glsl\nfeedback_pass=0\n");
    load(feedbackPreset);
    ShaderPipeline feedback;
    require(feedback.initialize(preset, error), qPrintable(error));
    source.fill(QColor(200, 0, 0));
    close(render(feedback, source, source.size(), {}, {}, 1).pixelColor(0, 0), 100, 0, 0,
          "unwritten feedback was not black");
    source.fill(QColor(0, 0, 200));
    close(render(feedback, source, source.size(), {}, {}, 2).pixelColor(0, 0), 50, 0, 100,
          "feedback pass did not retain previous pass output");
}

void settle() {
    QEventLoop loop;
    QTimer::singleShot(60, &loop, &QEventLoop::quit);
    loop.exec();
}
QImage capture(GameView& view) {
    view.show();
    settle();
    auto* gpu = view.findChild<QOpenGLWidget*>(QStringLiteral("gpuVideo"));
    require(gpu && gpu->isValid(), "GameView native OpenGL presentation unavailable");
    require(view.findChildren<QOpenGLWidget*>().size() == 1, "native context creation reentered and duplicated the GPU view");
    const QImage image = view.captureImage();
    require(!image.isNull(), "GameView GPU framebuffer is empty");
    return image;
}
void frameRepaintTest() {
    GameView view;
    view.resize(640, 480);
    QImage frame(320, 224, QImage::Format_RGB32);
    frame.fill(Qt::black);
    view.setFrame(frame, 4.0 / 3.0);
    view.show();
    settle();
    auto* gpu = view.findChild<QOpenGLWidget*>(QStringLiteral("gpuVideo"));
    require(gpu && gpu->isValid(), "frame repaint test requires native OpenGL");

    struct PaintCount : QObject {
        int count = 0;
        bool eventFilter(QObject*, QEvent* event) override {
            if (event->type() == QEvent::Paint) ++count;
            return false;
        }
    } parentPaints, videoPaints;
    view.installEventFilter(&parentPaints);
    gpu->installEventFilter(&videoPaints);
    for (int i = 0; i < 4; ++i) {
        frame.fill(i % 2 ? Qt::red : Qt::blue);
        view.setFrame(frame, 4.0 / 3.0);
        settle();
    }
    require(videoPaints.count >= 4, "frame arrival did not repaint OpenGL video");
    // Tolerate an incidental window expose while rejecting per-frame invalidation.
    require(parentPaints.count <= 1, "frame arrival repainted the raster parent");
    const auto image = gpu->grabFramebuffer();
    require(!image.isNull() && image.pixelColor(image.width()/2, image.height()/2).red() > 240,
            "latest frame did not reach the OpenGL framebuffer");
}

void screenshotWidgetTests() {
    GameView view;
    view.resize(920, 620);
    QImage source(32, 16, QImage::Format_RGB32);
    for (int y = 0; y < source.height(); ++y)
        for (int x = 0; x < source.width(); ++x)
            source.setPixelColor(x, y, x % 2 ? QColor(220, 40, 20) : QColor(20, 40, 220));
    view.setFrame(source, 4.0 / 3.0);
    QString error;
    require(view.setShaderPreset(QStringLiteral(":/shaders/refusion-dither.glslp"), &error), qPrintable(error));
    require(view.setShaderParameter(QStringLiteral("DITHER_STRENGTH"), 1), "screenshot shader parameter unavailable");
    capture(view);
    view.setPausedStatus(true);
    view.showOsd(QStringLiteral("Screenshot saved"));
    const QImage overlays = capture(view);
    const QImage clean = view.captureGameImage();
    require(clean.size() == source.size(), "shader screenshot differs from native dimensions");
    const QColor centre = clean.pixelColor(clean.width()/2, clean.height()/2);
    require(qAbs(centre.red()-120) <= 2 && qAbs(centre.blue()-120) <= 2,
            "clean native screenshot omitted the dither filter shader");
    require(view.captureImage() == overlays, "clean native screenshot changed visible OSD");
    require(view.setShaderPreset({}, &error), qPrintable(error));
    const QImage unfiltered = view.captureGameImage();
    require(unfiltered.size() == clean.size(), "disabling shader changed game dimensions");
    const QColor pixel = unfiltered.pixelColor(unfiltered.width()/2, unfiltered.height()/2);
    require(pixel == source.pixelColor(0, 0) || pixel == source.pixelColor(1, 0),
            "disabling shader did not restore unfiltered pixels");
}

void scriptOverlayWidgetTests() {
    GameView view;
    view.resize(801, 480);
    QImage source(32, 16, QImage::Format_RGB32);
    for (int y = 0; y < source.height(); ++y)
        for (int x = 0; x < source.width(); ++x)
            source.setPixelColor(x, y, x % 2 ? QColor(220, 40, 20) : QColor(20, 40, 220));
    view.setFrame(source, 4.0 / 3.0);
    QString error;
    require(view.setShaderPreset(QStringLiteral(":/shaders/refusion-dither.glslp"), &error),
            qPrintable(error));
    require(view.setShaderParameter(QStringLiteral("DITHER_STRENGTH"), 1), "script test shader parameter unavailable");
    const QImage stock = capture(view);
    const QImage clean = view.captureGameImage();

    auto overlay = std::make_shared<ScriptOverlay>();
    overlay->commands = {
        {ScriptPrimitive::Rectangle, ScriptSpace::Game, QRectF(12, 5, 8, 6),
         Qt::transparent, QColor(231, 89, 173)},
        {ScriptPrimitive::Rectangle, ScriptSpace::Game, QRectF(0, 4, 4, 4),
         Qt::transparent, Qt::green},
        {ScriptPrimitive::Rectangle, ScriptSpace::Hud, QRectF(8, 8, 8, 8),
         Qt::transparent, QColor(243, 177, 19)}
    };
    view.setFrame(source, 4.0 / 3.0, {}, {}, overlay);
    settle();
    auto* gpu = view.findChild<QOpenGLWidget*>(QStringLiteral("gpuVideo"));
    require(gpu, "overlay test lost the GPU view");
    const QImage painted = gpu->grabFramebuffer();
    const int midX = painted.width() / 2, midY = painted.height() / 2;
    const qreal dpr = view.devicePixelRatioF();
    const int hud = qRound(12 * dpr);
    require(painted.pixelColor(midX, midY) == QColor(231, 89, 173) &&
            painted.pixelColor(hud, hud) == QColor(243, 177, 19),
            "the shader changed the script overlay or its coordinate system");
    const int gameLeft = qRound(80.5 * dpr), edgeY = qRound(180 * dpr);
    require(painted.pixelColor(gameLeft, edgeY) == Qt::green &&
            painted.pixelColor(gameLeft - 1, edgeY) == Qt::black,
            "game overlay missed the device-aligned shader viewport edge");
    require(view.captureGameImage() == clean && view.captureImage() == stock,
            "script overlay leaked into a shader screenshot");
    view.setOsdEnabled(false);
    require(gpu->grabFramebuffer() == painted, "global OSD setting hid independent GPU script output");
}

void widgetTests(const QString& directory) {
    GameView view;
    view.resize(920, 620);
    QImage stripes(32, 16, QImage::Format_RGB32);
    for (int y = 0; y < stripes.height(); ++y)
        for (int x = 0; x < stripes.width(); ++x)
            stripes.setPixelColor(x, y, x % 2 ? QColor(220, 40, 20) : QColor(20, 40, 220));
    view.setFrame(stripes, 4.0 / 3.0);
    const QImage stock = capture(view);
    require(stock.pixelColor(0, stock.height() / 2) == QColor(Qt::black), "native GameView pillarbox is not black");
    QString error;
    require(view.setShaderPreset(QStringLiteral(":/shaders/refusion-dither.glslp"), &error), qPrintable(error));
    require(view.setShaderParameter(QStringLiteral("DITHER_STRENGTH"), 1), "native dither filter parameter cannot be set");
    const QImage filtered = capture(view);
    const QColor center = filtered.pixelColor(filtered.width() / 2, filtered.height() / 2);
    require(qAbs(center.red() - 120) <= 2 && qAbs(center.blue() - 120) <= 2, "GameView did not present dither filter output");
    require(filtered.pixelColor(0, filtered.height() / 2) == QColor(Qt::black), "shader colored GameView borders");

    require(!view.setShaderPreset(directory + QStringLiteral("/broken.glsl"), &error) && !error.isEmpty(),
            "GameView accepted a broken shader without an error");
    require(view.shaderPreset() == QStringLiteral(":/shaders/refusion-dither.glslp"), "failed shader replaced the working preset");
    require(capture(view) == filtered, "failed shader damaged the active pipeline");

    view.setPausedStatus(true);
    view.showOsd(QStringLiteral("Saved: slot 3"));
    const QImage shaderOsd = capture(view);
    const QImage cleanShader = view.captureGameImage();
    require(cleanShader.size() == stripes.size(), "shader screenshot differs from original console raster");
    require(cleanShader.pixelColor(cleanShader.width()/2, cleanShader.height()/2) == center,
            "native screenshot lost shader rendering");
    require(view.captureImage() == shaderOsd, "clean GPU screenshot changed the visible OSD");
    require(view.setShaderPreset({}, &error), qPrintable(error));
    const QImage stockOsd = capture(view);
    GameView rasterView;
    rasterView.resize(view.size());
    rasterView.setFrame(stripes, 4.0/3.0);
    rasterView.setPausedStatus(true);
    rasterView.showOsd(QStringLiteral("Saved: slot 3"));
    QImage rasterOsd(stockOsd.size(), QImage::Format_RGB32);
    rasterOsd.setDevicePixelRatio(view.devicePixelRatioF());
    rasterOsd.fill(Qt::magenta);
    rasterView.render(&rasterOsd);
    require(rasterView.findChildren<QOpenGLWidget*>().isEmpty(), "raster OSD reference unexpectedly used OpenGL");
    const QString captureDirectory = qEnvironmentVariable("KEGA_SHADER_CAPTURE_DIR");
    if (!captureDirectory.isEmpty()) {
        QDir().mkpath(captureDirectory);
        require(stock.save(captureDirectory + QStringLiteral("/gpu-stock.png")) &&
                filtered.save(captureDirectory + QStringLiteral("/gpu-dither.png")) &&
                shaderOsd.save(captureDirectory + QStringLiteral("/gpu-dither-osd.png")) &&
                rasterOsd.save(captureDirectory + QStringLiteral("/raster-osd.png")),
                "cannot save requested native GPU captures");
    }
    QRect textBounds;
    for (int y = 0; y < stockOsd.height(); ++y) {
        for (int x = 0; x < stockOsd.width(); ++x) {
            const QColor before = stockOsd.pixelColor(x, y);
            const QColor after = shaderOsd.pixelColor(x, y);
            for (const QColor& marker : {QColor(244,249,250), QColor(126,224,233)}) {
                require((before == marker) == (after == marker), "shader filtered native OSD text or outlines");
                if (marker == QColor(244,249,250))
                    require((before == marker) == (rasterOsd.pixelColor(x,y) == marker),
                            "native OSD glyphs differ from the unfiltered raster OSD");
                if (before == marker) textBounds |= QRect(x,y,1,1);
            }
        }
    }
    require(!textBounds.isEmpty() && textBounds.left() < 30 && textBounds.top() < 30 &&
            textBounds.right() < stockOsd.width() / 2 && textBounds.bottom() < stockOsd.height() / 2,
            "native OSD escaped the upper-left corner");

    view.setPausedStatus(false);
    view.setOsdEnabled(false);
    view.setIntegerScaling(true);
    const QImage integer = capture(view);
    // 16 source lines at integer 38x = 608 lines, with six black lines above/below.
    const int expectedTop = qRound(6 * view.devicePixelRatioF());
    require(integer.pixelColor(integer.width()/2, expectedTop - 1) == QColor(Qt::black) &&
            integer.pixelColor(integer.width()/2, expectedTop) != QColor(Qt::black),
            "GPU integer scaling no longer uses the original source height");
    view.hide();
    view.show();
    require(!capture(view).isNull(), "GPU presentation did not survive hide/show");
    view.close();

    GameView restored;
    restored.resize(920,620);
    restored.setFrame(stripes,4.0/3.0);
    require(restored.setShaderPreset(QStringLiteral(":/shaders/refusion-dither.glslp"), &error), qPrintable(error));
    require(restored.setShaderParameter(QStringLiteral("DITHER_STRENGTH"),1), "startup shader parameter restore failed");
    require(capture(restored) == filtered, "shader preset/parameters set before showing were lost");
    restored.close();
}
} // namespace

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    try {
        if (app.arguments().contains(QStringLiteral("--script-overlay-only"))) {
            scriptOverlayWidgetTests();
            std::puts("Lua script overlay with native shaders passed");
            return 0;
        }
        QTemporaryDir directory;
        require(directory.isValid(), "shader test scratch unavailable");
        const bool resourceOnly = app.arguments().contains(QStringLiteral("--resource-only"));
        const int externalIndex = app.arguments().indexOf(QStringLiteral("--external-preset"));
        if (!resourceOnly && externalIndex < 0) parserTests(directory.path());
        if (app.arguments().contains(QStringLiteral("--parser-only"))) {
            std::puts("Shader preset/parser tests passed");
            return 0;
        }
        QSurfaceFormat format;
        const bool es = app.arguments().contains(QStringLiteral("--gles"));
        format.setRenderableType(es ? QSurfaceFormat::OpenGLES : QSurfaceFormat::OpenGL);
        format.setVersion(es ? 3 : 2, es ? 0 : 1);
        format.setDepthBufferSize(0);
        QOpenGLContext context;
        context.setFormat(format);
        require(context.create(), "native OpenGL context unavailable (use --parser-only on headless platforms)");
        require(!es || context.isOpenGLES(), "The GLES test requires a real ES context");
        QOffscreenSurface surface;
        surface.setFormat(context.format());
        surface.create();
        require(surface.isValid() && context.makeCurrent(&surface), "cannot make GPU test context current");
        std::printf("GPU: %s; OpenGL: %s\n",
                    context.functions()->glGetString(GL_RENDERER),
                    context.functions()->glGetString(GL_VERSION));
        if (externalIndex >= 0) {
            require(externalIndex + 1 < app.arguments().size(), "external preset path missing");
            ShaderPreset preset; QString error;
            require(ShaderPreset::load(app.arguments()[externalIndex+1],preset,error),qPrintable(error));
            ShaderPipeline pipeline;
            require(pipeline.initialize(preset,error),qPrintable(error));
            QImage image(32,32,QImage::Format_RGB32); image.fill(QColor(120,80,40));
            const auto result=render(pipeline,image,QSize(64,64));
            require(!result.isNull() && result.pixelColor(32,32).red()>0,"external preset produced no output");
            std::puts("External shader preset compiled and rendered successfully");
            return 0;
        }
        if (resourceOnly) {
            memoryBudgetTests(directory.path());
            context.doneCurrent();
            screenshotWidgetTests();
            std::puts("Aggregate shader memory budget and clean native screenshot passed");
            return 0;
        }
        gpuTests(directory.path());
        advancedGpuTests(directory.path());
        if (app.arguments().contains(QStringLiteral("--gpu-only"))) {
            std::puts("Offscreen GLSL GPU tests passed");
            return 0;
        }
        context.doneCurrent();
        frameRepaintTest();
        widgetTests(directory.path());
        scriptOverlayWidgetTests();
        std::puts("Native GameView, unfiltered OSD, integer scaling and GLSL parser, GPU multipass, alpha, orientation, borders and native dither blending tests passed");
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "Shader test failed: %s\n", e.what());
        return 1;
    }
}
