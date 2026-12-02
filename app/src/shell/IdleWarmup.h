// SPDX-License-Identifier: MPL-2.0
#pragma once
#include <QApplication>
#include <QElapsedTimer>
#include <QEvent>
#include <QObject>
#include <QTimer>
#include <functional>

namespace shell {
// UI widgets must be created on the GUI thread. Warm exactly one small
// workspace per idle slice; never enter a nested event loop or load files.
class IdleWarmup final:public QObject {
public:
    using Ready=std::function<bool()>;
    using Step=std::function<bool()>; // true when no more work remains
    IdleWarmup(QObject* parent,Ready ready,Step step,int idleMs=1200,int sliceMs=450)
        :QObject(parent),ready_(std::move(ready)),step_(std::move(step)),idleMs_(idleMs),sliceMs_(sliceMs){
        timer_.setSingleShot(true);lastInput_.start();
        connect(&timer_,&QTimer::timeout,this,[this]{tick();});
        qApp->installEventFilter(this);
        timer_.start(idleMs_);
    }
    ~IdleWarmup() override {if(qApp)qApp->removeEventFilter(this);}
    void stop(){done_=true;timer_.stop();if(qApp)qApp->removeEventFilter(this);}
    bool finished()const{return done_;}
protected:
    bool eventFilter(QObject*,QEvent* e)override{
        switch(e->type()){
        case QEvent::MouseButtonPress:case QEvent::MouseButtonRelease:case QEvent::MouseMove:
        case QEvent::KeyPress:case QEvent::KeyRelease:case QEvent::Wheel:
        case QEvent::TouchBegin:case QEvent::TouchUpdate:case QEvent::TouchEnd:
            lastInput_.restart();break;
        default:break;
        }
        return false;
    }
private:
    void tick(){
        if(done_)return;
        if(lastInput_.elapsed()<idleMs_||!ready_()){timer_.start(sliceMs_);return;}
        QElapsedTimer cost;cost.start();
        if(step_()){stop();return;}
        // Long native initialization cannot be interrupted mid-call. Give
        // the UI additional idle time before starting another expensive step.
        const auto duration=cost.elapsed();
        timer_.start(duration>250?qMax(sliceMs_,1500):sliceMs_);
    }
    Ready ready_;Step step_;int idleMs_,sliceMs_;bool done_=false;QTimer timer_;QElapsedTimer lastInput_;
};
}
