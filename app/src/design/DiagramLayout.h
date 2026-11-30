// SPDX-License-Identifier: MPL-2.0
#pragma once
#include "DesignDocument.h"
#include <QQueue>
#include <algorithm>
#include <QTransform>
namespace dung::design {
// Deterministic layered layout for directed acyclic graphs. Do not change
// groups, locked objects, size, rotation, text, link styles or IDs.
// Grow the canvas if required, never shrink it; reject oversized layouts.
inline bool layoutDiagram(Document& doc,QString* error=nullptr){
    auto fail=[&](const QString& why){if(error)*error=why;return false;};
    if(!doc.diagram||!valid(doc)||doc.nodes.isEmpty())return fail(QStringLiteral("Cần một sơ đồ hợp lệ."));
    for(const auto& n:doc.nodes)if(n.locked||n.group||n.hidden)return fail(QStringLiteral("Hãy hiện các layer, mở khóa và bỏ nhóm trước khi tự bố trí."));
    Document next=doc;
    QHash<int,int> index;const int count=int(next.nodes.size());
    QVector<int> indegree(count,0),rank(count,0);
    QVector<QVector<int>> edges(count);
    for(int i=0;i<count;++i)index.insert(next.nodes[i].id,i);
    for(const auto& e:next.links){int a=index.value(e.from),b=index.value(e.to);edges[a].append(b);++indegree[b];}
    QQueue<int> queue;for(int i=0;i<count;++i)if(!indegree[i])queue.enqueue(i);
    int visited=0,maxRank=0;
    while(!queue.isEmpty()){
        const int i=queue.dequeue();++visited;maxRank=qMax(maxRank,rank[i]);
        for(int j:edges[i]){rank[j]=qMax(rank[j],rank[i]+1);if(--indegree[j]==0)queue.enqueue(j);}
    }
    if(visited!=count)return fail(QStringLiteral("Sơ đồ có vòng lặp; hãy bố trí thủ công hoặc bỏ vòng lặp."));
    QVector<QVector<int>> columns(maxRank+1);
    QVector<QSizeF> visual(count);
    for(int i=0;i<count;++i){
        columns[rank[i]].append(i);
        QTransform transform;transform.rotate(next.nodes[i].rotation);
        visual[i]=transform.mapRect(QRectF(QPointF(0,0),next.nodes[i].bounds.size())).size();
    }
    constexpr qreal margin=48,gapX=96,gapY=44;
    qreal totalWidth=margin,totalHeight=0;
    QVector<qreal> widths,heights;
    for(const auto& col:columns){
        qreal w=0,h=0;
        for(int i:col){w=qMax(w,visual[i].width());h+=visual[i].height();}
        h+=gapY*qMax(0,int(col.size())-1);
        widths.append(w);heights.append(h);totalWidth+=w+gapX;totalHeight=qMax(totalHeight,h);
    }
    totalWidth+=margin-gapX;totalHeight+=2*margin;
    if(totalWidth>4096||totalHeight>4096)return fail(QStringLiteral("Sơ đồ vượt khổ tối đa 4096 × 4096 px."));
    next.page=QSize(qMax(next.page.width(),qCeil(totalWidth)),qMax(next.page.height(),qCeil(totalHeight)));
    qreal x=(next.page.width()-totalWidth)/2+margin;
    for(int c=0;c<columns.size();++c){
        qreal y=(next.page.height()-heights[c])/2;
        for(int i:columns[c]){
            next.nodes[i].bounds.moveCenter(QPointF(x+widths[c]/2,y+visual[i].height()/2));
            y+=visual[i].height()+gapY;
        }
        x+=widths[c]+gapX;
    }
    if(!valid(next))return fail(QStringLiteral("Không tạo được bố cục hợp lệ."));
    doc=std::move(next);if(error)error->clear();return true;
}
}
