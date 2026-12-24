#pragma once
#include <QPainter>
#include <QPainterPath>
#include <QStringView>
#include <array>
#include <cmath>

// Small region markers for the library. Rasterize each design once, independently
// of the platform font, and draw at the same logical scale as the favorite star.
namespace RegionFlags {
enum class Id { None, World, USA, Europe, Japan, Korea, Taiwan, Brazil, China, Russia,
                France, Germany, Italy, UK, Spain, Sweden, Australia, NewZealand, Mexico, Portugal, Count };

inline Id identify(QStringView name) {
    static constexpr struct { QStringView name; Id id; } entries[] = {
        {u"World",Id::World},{u"USA",Id::USA},{u"United States",Id::USA},
        {u"Europe",Id::Europe},{u"Japan",Id::Japan},{u"Korea",Id::Korea},
        {u"South Korea",Id::Korea},{u"Taiwan",Id::Taiwan},{u"Brazil",Id::Brazil},
        {u"China",Id::China},{u"Russia",Id::Russia},{u"France",Id::France},
        {u"Germany",Id::Germany},{u"Italy",Id::Italy},{u"United Kingdom",Id::UK},
        {u"Spain",Id::Spain},{u"Portugal",Id::Portugal},{u"Sweden",Id::Sweden},{u"Australia",Id::Australia},
        {u"New Zealand",Id::NewZealand},{u"Mexico",Id::Mexico}
    };
    for(const auto& entry:entries)
        if(name.compare(entry.name,Qt::CaseInsensitive)==0)return entry.id;
    return Id::None;
}

struct Pair { Id first=Id::None, second=Id::None; };
inline Pair parse(QStringView regions) {
    Pair result;
    while(!regions.isEmpty()){
        const auto separator=regions.indexOf(u'/');
        const Id id=identify((separator<0?regions:regions.left(separator)).trimmed());
        if(id==Id::None)return {};
        if(result.first==Id::None)result.first=id;
        else if(id!=result.first && id!=result.second){
            if(result.second!=Id::None)return {Id::World};
            result.second=id;
        }
        if(separator<0)break;
        regions=regions.sliced(separator+1);
        if(regions.isEmpty())return {};
    }
    return result;
}

inline QImage render(Id id) {
    QImage image(120,80,QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter p(&image);
    p.setRenderHint(QPainter::Antialiasing);
    p.scale(4,4);
    const QColor white(Qt::white), red(212,30,55), blue(16,54,143), navy(13,40,104), gold(255,209,36);
    p.setPen(Qt::NoPen);
    auto rect=[&](qreal x,qreal y,qreal w,qreal h,QColor c){p.fillRect(QRectF(x,y,w,h),c);};
    auto base=[&](QColor c){rect(0,0,30,20,c);};
    auto disc=[&](qreal x,qreal y,qreal r,QColor c){p.setBrush(c);p.drawEllipse(QPointF(x,y),r,r);};
    auto star=[&](qreal x,qreal y,qreal r,QColor c){
        QPolygonF shape;
        for(int i=0;i<10;++i){
            const auto angle=i*0.62831853, radius=i%2?r*.45:r;
            shape<<QPointF(x+radius*std::sin(angle),y-radius*std::cos(angle));
        }
        p.setBrush(c);p.drawPolygon(shape);
    };
    auto jack=[&]{
        base(navy);
        for(auto c:{white,red}){
            const bool outer=c==white;
            p.setPen(QPen(c,outer?4:1.6));
            p.drawLine(0,0,30,20);p.drawLine(0,20,30,0);
        }
        p.setPen(Qt::NoPen);
        rect(0,6.6,30,6.8,white);rect(11.6,0,6.8,20,white);
        rect(0,8,30,4,red);rect(13,0,4,20,red);
    };
    if(id==Id::World){
        disc(15,10,9.5,QColor(30,132,203));
        p.setPen(QPen(white,1.3));p.setBrush(Qt::NoBrush);
        p.drawEllipse(QPointF(15,10),9,9);p.drawEllipse(QPointF(15,10),4,9);
        p.drawLine(6,10,24,10);p.drawLine(8,5,22,5);p.drawLine(8,15,22,15);
        return image;
    }
    QPainterPath outline;
    outline.addRoundedRect(QRectF(0,0,30,20),2,2);
    p.setClipPath(outline);
    switch(id){
    case Id::Japan: base(white);disc(15,10,6,QColor(188,0,45));break;
    case Id::Europe:
        base(QColor(0,51,153));
        for(int i=0;i<12;++i)star(15+6.6*std::sin(i*.52359878),10-6.6*std::cos(i*.52359878),1.42,gold);
        break;
    case Id::USA:
        base(white);
        for(int i=0;i<13;i+=2)rect(0,i*20./13,30,20./13,red);
        rect(0,0,13,10.8,navy);
        for(int y=0;y<5;++y)for(int x=0;x<5-y%2;++x)disc(1.5+2.5*x+(y%2)*1.25,1.4+2*y,.63,white);
        break;
    case Id::Korea:
        base(white);p.save();p.translate(15,10);p.rotate(30);
        disc(0,0,5.3,red);p.setBrush(blue);p.drawPie(QRectF(-5.3,-5.3,10.6,10.6),0,-180*16);
        disc(-2.65,0,2.65,red);disc(2.65,0,2.65,blue);p.restore();
        for(int x:{-1,1})for(int y:{-1,1}){
            p.save();p.translate(15+x*9,10+y*5.5);p.rotate(30*x*y);
            for(int i=-1;i<=1;++i)rect(i*1.6-.5,-2.5,1,5,Qt::black);
            p.restore();
        }
        break;
    case Id::Taiwan:
        base(red);rect(0,0,15,10,blue);
        for(int i=0;i<12;++i){p.save();p.translate(7.5,5);p.rotate(i*30);
            p.setBrush(white);p.drawPolygon(QPolygonF{{-.5,-2},{0,-4},{.5,-2}});p.restore();}
        disc(7.5,5,2,white);break;
    case Id::Brazil:
        base(QColor(0,151,57));p.setBrush(gold);p.drawPolygon(QPolygonF{{2,10},{15,2},{28,10},{15,18}});
        disc(15,10,5,navy);p.setPen(QPen(white,1));p.drawArc(QRectF(2,9,21,16),26*16,62*16);break;
    case Id::China:
        base(QColor(222,31,38));star(5,5,3.3,gold);
        for(auto pt:{QPointF(10,2),QPointF(12,4),QPointF(12,7),QPointF(10,9)})star(pt.x(),pt.y(),1.15,gold);
        break;
    case Id::France: case Id::Italy: case Id::Mexico:
        base(white);rect(0,0,10,20,id==Id::France?blue:QColor(0,136,83));rect(20,0,10,20,red);
        if(id==Id::Mexico){disc(15,10,2.8,QColor(86,123,55));disc(15,9,1.9,QColor(163,102,36));}
        break;
    case Id::Germany: base(red);rect(0,0,30,6.67,Qt::black);rect(0,13.33,30,6.67,gold);break;
    case Id::Russia: base(blue);rect(0,0,30,6.67,white);rect(0,13.33,30,6.67,red);break;
    case Id::Portugal:
        base(QColor(218,23,37));rect(0,0,12,20,QColor(0,105,58));
        disc(12,10,5,gold);disc(12,10,3.8,red);
        rect(9.7,7.5,4.6,4.3,white);disc(12,11,2.1,white);
        for(int i=-1;i<=1;++i)disc(12,10+i*1.6,.62,blue);
        disc(10.5,10,.62,blue);disc(13.5,10,.62,blue);break;
    case Id::Spain: base(red);rect(0,5,30,10,gold);rect(7,8,4,5,red);break;
    case Id::Sweden: base(QColor(0,106,167));rect(9,0,4,20,gold);rect(0,8,30,4,gold);break;
    case Id::UK: jack();break;
    case Id::Australia: case Id::NewZealand:
        base(navy);p.save();p.setClipRect(QRectF(0,0,15,10),Qt::IntersectClip);p.scale(.5,.5);jack();p.restore();
        if(id==Id::Australia)star(7.5,15,3.3,white);
        for(auto pt:{QPointF(22,4),QPointF(18,9),QPointF(26,8),QPointF(22,16)}){
            star(pt.x(),pt.y(),2.1,white);
            if(id==Id::NewZealand)star(pt.x(),pt.y(),1.35,red);
        }
        break;
    default:break;
    }
    p.setClipping(false);p.setBrush(Qt::NoBrush);p.setPen(QPen(QColor(142,155,172,175),1.1));p.drawPath(outline);
    return image;
}

inline const QImage& icon(Id id) {
    static std::array<QImage,int(Id::Count)> cache;
    auto& image=cache[int(id)];
    if(image.isNull())image=render(id);
    return image;
}
} // namespace RegionFlags
