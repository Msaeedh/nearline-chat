#include <functional>
#include <memory>
#include <QVariantMap>
#include <QVariantList>
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlComponent>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QPointingDevice>
#include <QtGui/qtestsupport_gui.h>
#include <QThread>
#include <QElapsedTimer>

namespace {
class TouchSequence : public QTest::QTouchEventSequence {
public:
    TouchSequence(QWindow *window,QPointingDevice *device):QTouchEventSequence(window,device,false){}
};
void tap(QQuickWindow *window,QPointF point,QPointingDevice *device){
    TouchSequence sequence(window,device);
    sequence.press(0,point.toPoint(),window).commit();
    sequence.release(0,point.toPoint(),window).commit();
}
QQuickItem *visibleItem(QQuickItem *root,const QString &name){
    if(root->isVisible()&&root->objectName()==name)return root;
    for(auto *child:root->childItems())if(auto *item=visibleItem(child,name))return item;
    return nullptr;
}
bool await(const std::function<bool()> &condition) {
    QElapsedTimer clock; clock.start();
    while(clock.elapsed()<2000) {
        QCoreApplication::processEvents();
        if(condition())return true;
        QThread::msleep(8);
    }
    return condition();
}
#define CHECK(x) do { if(!(x)){qCritical("Unified chat pane failed line %d",__LINE__);return 1;} } while(false)
}
int main(int argc,char **argv){
    QGuiApplication app(argc,argv); QQuickStyle::setStyle("Basic");
    QQmlApplicationEngine engine;
    QQmlComponent fixture(&engine);
    fixture.setData(R"(
import QtQuick
import QtQuick.Controls
import "qrc:/nearline/qml"
ApplicationWindow {
    id: win
    width: 640; height: 480; visible: true
    property string sentGroup: ""
    property string sentText: ""
    property string sentReply: ""
    property string readKey: ""
    property string reactionKey: ""
    property string reactionValue: ""
    property int reactionCalls: 0
    property int pinCalls: 0
    property bool pinValue: true
    property string pinKey: ""
    property int mutationCalls: 0
    property string mutationText: ""
    property string mutationKey: ""
    property bool mutationDelete: false
    property int mutationRevision: -1
    property var drafts: ({})
    property var testGroup: ({conversationId:"group1",name:"Same account",
        messages:[{kind:"text",text:"Imported text ".repeat(40),outgoing:false,homeUnread:true,sourceRecordKey:"source-record",canReplyFromAccount:true,reactionEnabled:true,myReaction:"",peerReaction:"❤️",accountPinKnown:true,accountPinned:true,pinEnabled:true},
                  {kind:"text",text:"Local",outgoing:true,delivery:"read",time:"12:34",sourceRecordKey:"local-record",canRouteMutation:true,accountMutationRevision:2,accountReplyTo:"raw-id",accountReplyKnown:true,replyTargetSourceRecordKey:"source-record",replyAvailable:true}]})
    QtObject {
        id: mockTheme
        property bool handheld: false
        property color sidebar: "#ffffff"; property color raised: "#eeeeee"
        property color tone: "#d8efe0"; property color ink: "#222222"
        property color hint: "#444444"; property color divider: "#bbbbbb"
        property color accent: "#326b40"; property color accentInk: "#ffffff"
    }
    QtObject {
        id: mockHub
        function sendExperimentalUnified(group, text) { win.sentGroup=group; win.sentText=text; return "op1" }
        function sendExperimentalUnifiedReply(group, key, text) { win.sentGroup=group; win.sentReply=key; win.sentText=text; return "reply-op1" }
        function readExperimentalUnified(group, key) { if(group==="group1")win.readKey=key; return true }
        function reactExperimentalUnified(group,key,emoji) {
            if(group!=="group1"||key!=="source-record")return false
            win.reactionKey=key;win.reactionValue=emoji;win.reactionCalls++
            const messages=win.testGroup.messages.map(row=>row.sourceRecordKey===key ? Object.assign({},row,{myReaction:emoji}) : row)
            win.testGroup=Object.assign({},win.testGroup,{messages:messages})
            return true
        }
        function mutateExperimentalUnified(group,key,text,remove,revision) {
            if(group!=="group1"||key!=="local-record"||revision!==2)return ""
            win.mutationCalls++;win.mutationKey=key;win.mutationText=text;win.mutationDelete=remove;win.mutationRevision=revision
            const messages=win.testGroup.messages.map(row=>row.sourceRecordKey===key ? Object.assign({},row,{routedMutationPending:true,routedMutationStatus:"pending"}) : row)
            win.testGroup=Object.assign({},win.testGroup,{messages:messages})
            return "queued-mutation"
        }
        function pinExperimentalUnified(group,key,pin) {
            if(group!=="group1"||key!=="source-record")return false
            win.pinKey=key;win.pinValue=pin;win.pinCalls++
            const messages=win.testGroup.messages.map(row=>row.sourceRecordKey===key ? Object.assign({},row,{accountPinned:pin}) : row)
            win.testGroup=Object.assign({},win.testGroup,{messages:messages})
            return true
        }
    }
    QtObject {
        id: mockPrefs
        property int chatFontSize: 15
        property var conversationState: win.drafts
        function saveConversationDraft(key, text) {
            const next=Object.assign({},win.drafts); next[key]={draft:text}; win.drafts=next
        }
    }
    AccountConversationPane {
        anchors.fill: parent
        theme: mockTheme; hub: mockHub; preferences: mockPrefs
        active: true; group: win.testGroup
    }
}
    )",QUrl("qrc:/unified-test.qml"));
    std::unique_ptr<QObject> root(fixture.create());
    if(!root)for(const auto&e:fixture.errors())qCritical()<<e.toString();
    CHECK(root);
    auto *pane=root->findChild<QObject*>("unifiedAccountConversationPane");
    auto *composer=root->findChild<QObject*>("unifiedAccountComposer");
    auto *timeline=root->findChild<QObject*>("unifiedAccountTimeline");
    CHECK(pane&&composer&&timeline);
    CHECK(await([&]{return timeline->property("count").toInt()==2&&root->property("readKey")=="source-record";}));
    auto *window=qobject_cast<QQuickWindow*>(root.get());CHECK(window);
    QQuickItem *delivery=nullptr;
    CHECK(await([&]{delivery=visibleItem(window->contentItem(),"unifiedDelivery_1");return delivery&&delivery->property("text")==QString::fromUtf8("12:34 · ✓✓");}));
    const auto initialGroup=root->property("testGroup").toMap();
    auto queuedGroup=initialGroup;auto queuedRows=queuedGroup.value("messages").toList();auto queued=queuedRows[1].toMap();queued["delivery"]="queued";queuedRows[1]=queued;queuedGroup["messages"]=queuedRows;
    CHECK(root->setProperty("testGroup",queuedGroup));
    CHECK(await([&]{delivery=visibleItem(window->contentItem(),"unifiedDelivery_1");return delivery&&delivery->property("text").toString().contains("Queued")&&!delivery->property("text").toString().contains(QString::fromUtf8("✓"));}));
    CHECK(root->setProperty("testGroup",initialGroup));
    QQuickItem *expand=nullptr,*longLabel=nullptr;
    CHECK(await([&]{expand=visibleItem(window->contentItem(),"expandMessage_source-record");longLabel=visibleItem(window->contentItem(),"messageText_source-record");return expand&&longLabel;}));
    CHECK(longLabel->property("text").toString().size()<=201);
    CHECK(QMetaObject::invokeMethod(expand,"clicked"));
    CHECK(await([&]{return longLabel->property("text").toString().size()==QString("Imported text ").repeated(40).size();}));
    CHECK(QMetaObject::invokeMethod(expand,"clicked"));
    CHECK(await([&]{return longLabel->property("text").toString().size()<=201;}));
    auto *touchscreen=QTest::createTouchDevice(QInputDevice::DeviceType::TouchScreen);
    QQuickItem *bubble=nullptr;
    CHECK(await([&]{bubble=visibleItem(window->contentItem(),"unifiedMessageBubble_0");return bubble!=nullptr;}));
    QPointF center=bubble->mapToScene(QPointF(bubble->width()/2,10));
    tap(window,center,touchscreen);tap(window,center,touchscreen);
    CHECK(await([&]{return root->property("reactionCalls").toInt()==1&&root->property("reactionValue")=="👍";}));
    QQuickItem *badge=nullptr;
    CHECK(await([&]{badge=visibleItem(window->contentItem(),"unifiedOwnReaction_0");return badge!=nullptr;}));
    tap(window,badge->mapToScene(QPointF(badge->width()/2,badge->height()/2)),touchscreen);
    CHECK(await([&]{return root->property("reactionCalls").toInt()==2&&root->property("reactionValue").toString().isEmpty();}));
    CHECK(QMetaObject::invokeMethod(pane,"openPinned"));
    QQuickItem *original=nullptr;
    CHECK(await([&]{original=visibleItem(window->contentItem(),"conversationResult_source-record");return original!=nullptr;}));
    CHECK(QMetaObject::invokeMethod(original,"clicked"));
    CHECK(await([&]{return pane->property("highlightedKey")=="source-record";}));
    CHECK(QMetaObject::invokeMethod(pane,"openPinned"));
    QQuickItem *unpin=nullptr;
    CHECK(await([&]{unpin=visibleItem(window->contentItem(),"unpinLocal_source-record");return unpin!=nullptr;}));
    CHECK(QMetaObject::invokeMethod(unpin,"clicked"));
    CHECK(await([&]{return root->property("pinCalls").toInt()==1&&!root->property("pinValue").toBool()&&root->property("pinKey")=="source-record";}));
    auto *browser=root->findChild<QObject*>("unifiedPinnedBrowser");CHECK(browser);
    CHECK(QMetaObject::invokeMethod(browser,"close"));
    QQuickItem *pinMenu=nullptr;
    CHECK(await([&]{pinMenu=visibleItem(window->contentItem(),"unifiedPinMenu_0");return pinMenu!=nullptr;}));
    CHECK(QMetaObject::invokeMethod(pinMenu,"clicked"));
    QQuickItem *pinAction=nullptr;
    CHECK(await([&]{pinAction=visibleItem(window->contentItem(),"unifiedPinAction_0");return pinAction!=nullptr;}));
    CHECK(QMetaObject::invokeMethod(pinAction,"triggered"));
    CHECK(await([&]{return root->property("pinCalls").toInt()==2&&root->property("pinValue").toBool();}));
    QQuickItem *quote=nullptr;
    CHECK(await([&]{quote=visibleItem(window->contentItem(),"unifiedReplyQuote_1");return quote&&quote->property("enabled").toBool();}));
    CHECK(quote->property("message").toMap().value("sourceRecordKey")=="source-record");
    CHECK(QMetaObject::invokeMethod(quote,"clicked"));
    CHECK(await([&]{return pane->property("highlightedKey")=="source-record";}));
    CHECK(await([&]{pinMenu=visibleItem(window->contentItem(),"unifiedPinMenu_0");return pinMenu!=nullptr;}));
    CHECK(QMetaObject::invokeMethod(pinMenu,"clicked"));
    QQuickItem *replyAction=nullptr;
    CHECK(await([&]{replyAction=visibleItem(window->contentItem(),"unifiedReplyAction_0");return replyAction!=nullptr;}));
    CHECK(QMetaObject::invokeMethod(replyAction,"triggered"));
    CHECK(await([&]{return pane->property("replySelectionKey")=="source-record";}));
    CHECK(composer->setProperty("text","reply body"));
    CHECK(QMetaObject::invokeMethod(pane,"send"));
    CHECK(await([&]{return root->property("sentReply")=="source-record"&&root->property("sentText")=="reply body"&&pane->property("replySelectionKey").toString().isEmpty();}));
    QQuickItem *mutationMenu=nullptr;
    CHECK(await([&]{mutationMenu=visibleItem(window->contentItem(),"unifiedPinMenu_1");return mutationMenu!=nullptr;}));
    CHECK(QMetaObject::invokeMethod(mutationMenu,"clicked"));
    QQuickItem *deleteAction=nullptr;
    CHECK(await([&]{deleteAction=visibleItem(window->contentItem(),"unifiedDeleteAction_1");return deleteAction!=nullptr;}));
    CHECK(QMetaObject::invokeMethod(deleteAction,"triggered"));
    auto *mutationPopup=root->findChild<QObject*>("unifiedMutationPopup");CHECK(mutationPopup);
    CHECK(await([&]{return mutationPopup->property("visible").toBool();}));
    CHECK(QMetaObject::invokeMethod(mutationPopup,"close"));
    CHECK(await([&]{return !mutationPopup->property("visible").toBool()&&root->property("mutationCalls").toInt()==0;}));
    CHECK(await([&]{mutationMenu=visibleItem(window->contentItem(),"unifiedPinMenu_1");return mutationMenu!=nullptr;}));
    CHECK(QMetaObject::invokeMethod(mutationMenu,"clicked"));
    QQuickItem *editAction=nullptr;
    CHECK(await([&]{editAction=visibleItem(window->contentItem(),"unifiedEditAction_1");return editAction!=nullptr;}));
    CHECK(QMetaObject::invokeMethod(editAction,"triggered"));
    auto *editText=root->findChild<QObject*>("unifiedMutationEditor");CHECK(editText);
    CHECK(await([&]{return mutationPopup->property("visible").toBool()&&editText->property("text")=="Local";}));
    CHECK(editText->setProperty("text","new line\nسلام"));
    CHECK(QMetaObject::invokeMethod(pane,"submitMutation"));
    CHECK(await([&]{return root->property("mutationCalls").toInt()==1&&root->property("mutationKey")=="local-record"&&root->property("mutationText")=="new line\nسلام"&&!root->property("mutationDelete").toBool()&&root->property("mutationRevision").toInt()==2;}));
    CHECK(await([&]{return !mutationPopup->property("visible").toBool()&&!visibleItem(window->contentItem(),"unifiedPinMenu_1");}));
    CHECK(composer->setProperty("text","new text"));
    CHECK(QMetaObject::invokeMethod(pane,"send"));
    CHECK(await([&]{return root->property("sentGroup")=="group1"&&root->property("sentText")=="new text"&&composer->property("text").toString().isEmpty();}));
    CHECK(composer->setProperty("text","draft one"));
    CHECK(root->setProperty("testGroup",QVariantMap{{"conversationId","group2"},{"name","Other"},{"messages",QVariantList{}}}));
    CHECK(await([&]{return composer->property("text").toString().isEmpty();}));
    CHECK(root->setProperty("testGroup",QVariantMap{{"conversationId","group1"},{"name","Same account"},{"messages",QVariantList{}}}));
    CHECK(await([&]{return composer->property("text")=="draft one";}));
    return 0;
}
