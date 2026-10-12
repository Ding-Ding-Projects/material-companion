import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
Frame {
 id: card
 objectName: "review.pending-request"
 required property var record
 property bool busy: false
 readonly property alias reviewControl: openReview
 signal reviewRequested(string projectId, string requestId)
 signal withdrawRequested(string projectId, string requestId)
 function tr(en, zh) {const revision=workspace.settings;return workspace.label(en,zh)}
 ColumnLayout {
  anchors.fill: parent
  Label { textFormat: Text.PlainText; text: card.tr("Pending native request", "待處理原生請求"); font.bold: true }
  Label { textFormat: Text.PlainText; text: card.tr("Project", "專案")+": "+workspace.displayValue(card.record.projectId); wrapMode: Text.WrapAnywhere; Layout.fillWidth: true }
  Label { textFormat: Text.PlainText; text: card.tr("Request", "請求")+": "+workspace.displayValue(card.record.requestId); wrapMode: Text.WrapAnywhere; Layout.fillWidth: true }
  Label { textFormat: Text.PlainText; text: card.tr("Action", "操作")+": "+workspace.displayValue(card.record.actionId || ""); wrapMode: Text.WrapAnywhere; Layout.fillWidth: true }
  Label { textFormat: Text.PlainText; text: card.tr("Scope", "範圍")+": "+workspace.displayValue(card.record.scope || ""); wrapMode: Text.WrapAnywhere; Layout.fillWidth: true }
  Label { textFormat: Text.PlainText; text: card.tr("Target URL", "目標 URL")+": "+workspace.displayValue(card.record.url || ""); wrapMode: Text.WrapAnywhere; Layout.fillWidth: true }
  Label { textFormat: Text.PlainText; text: card.tr("State", "狀態")+": "+card.record.state; wrapMode: Text.WrapAnywhere; Layout.fillWidth: true }
  Label { textFormat: Text.PlainText; text: card.tr("Expires (Unix seconds)", "到期時間（Unix 秒）")+": "+card.record.expiresAt; wrapMode: Text.WrapAnywhere; Layout.fillWidth: true }
  RowLayout {
   Button { id: openReview; objectName: "review.pending-open"; text: card.tr("Review exact request", "檢視實際請求"); highlighted: true; enabled: !card.busy && card.record.state === "pending"; onClicked: card.reviewRequested(card.record.projectId,card.record.requestId) }
   Button { objectName: "review.pending-withdraw"; text: card.tr("Decline request", "拒絕請求"); enabled: !card.busy && card.record.state === "pending"; onClicked: card.withdrawRequested(card.record.projectId,card.record.requestId) }
  }
 }
}
