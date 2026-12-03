#pragma once
#include "MovieTape.h"
#include "InputDisplay.h"
#include "TasInputEditor.h"
#include <QVector>
#include <QString>

struct TasCommand {
    enum Kind { New, Import, Close, Rows, Seek, Cancel, Play, Record, Step,
        BeginGroup, EndGroup, Buttons, Value, Insert, Delete, Clear, Copy, Paste,
        Shift, Undo, Redo, Export, SaveProject, LoadProject, AddMarker, RemoveMarker,
        SaveBranch, LoadBranch, RemoveBranch, AutoSave, Repeat, Truncate } kind=Rows;
    quint64 first=0,count=1,request=0;
    qint64 value=0;
    unsigned player=0;
    quint16 mask=0;
    // Value fields: 0=buttons, 1=X, 2=Y, 3=offscreen, 4=reset,
    // Pico: 16=enabled,17=page,33=key,34=shift,35=voice event,36=keyboard;
    // 40/41=pen X/Y,42/43=mouse delta,44=flags bit,45=direction bit,
    // 46=accessory bit,47=mouse button bit (bit index in player).
    unsigned field=0;
    QString path;
};
struct TasSnapshot {
    bool active=false,busy=false,seeking=false,playing=false,recording=false,dirty=false;
    bool canUndo=false,canRedo=false,clipboard=false,frameValid=false;
    quint64 frames=0,position=0,target=0,revision=0,first=0,viewRequest=0;
    quint64 calculatedThrough=0;
    qsizetype cacheBytes=0,inputBytes=0;
    double fps=60;
    QString error,path,gameName;
    QJsonObject metadata;
    std::vector<TasInputEditor::Marker> markers;
    std::vector<TasInputEditor::Branch> branches;
    InputDisplayState topology;
    QVector<MovieInput> rows;
};
