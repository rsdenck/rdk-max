import QtQuick
import QtQuick.Window
import "."

Window {
    id: root
    visible: true
    width: orbSize
    height: orbSize
    color: "transparent"
    flags: Qt.FramelessWindowHint | Qt.WindowStaysOnTopHint | Qt.Tool
    title: "Matrix"

    property int orbSize: 148
    property real mic: 0
    property string vState: "repouso"
    property bool speaking: false
    property bool ready: false
    property bool busy: false
    property string partial: ""
    property real pulse: 0
    property bool active: root.vState === "ouvindo" || root.vState === "pensando" || root.vState === "executando" || root.vState === "falando" || root.busy
    // flutuação pela tela
    property real targetX: 0
    property real targetY: 0
    property bool floating: true
    property bool dragging: false
    property real floatPhase: Math.random() * 100

    function syncTheme() {
        Theme.mode = (matrix.themeMode === "light") ? 1 : 0
        Theme.accent = matrix.accent
        Theme.accent2 = Qt.lighter(matrix.accent, 1.45)
        Theme.accentDeep = Qt.darker(matrix.accent, 1.7)
    }

    function newTarget() {
        var margin = 30
        var maxX = Math.max(margin, Screen.width - width - margin)
        var maxY = Math.max(margin, Screen.height - height - margin)
        targetX = margin + Math.random() * (maxX - margin)
        targetY = margin + Math.random() * (maxY - margin)
    }

    Component.onCompleted: {
        syncTheme()
        root.x = Screen.width - width - 32
        root.y = Screen.height - height - 64
        root.newTarget()
    }

    Timer {
        interval: 40; running: true; repeat: true
        onTriggered: { root.pulse += 0.065; if (root.pulse > Math.PI*2) root.pulse -= Math.PI*2; waveCanvas.requestPaint() }
    }

    // movimento flutuante pela tela inteira
    Timer {
        interval: 20; running: true; repeat: true
        onTriggered: {
            if (root.dragging || !root.floating) return
            root.floatPhase += 0.02
            var dx = root.targetX - root.x
            var dy = root.targetY - root.y
            var dist = Math.sqrt(dx*dx + dy*dy)
            var speed = root.active ? 2.4 : 1.0
            // leve ondulação senoidal para movimento natural
            var wob = Math.sin(root.floatPhase * 1.7) * 0.4
            if (dist < 8) {
                root.newTarget()
            } else {
                root.x += (dx/dist) * speed + wob
                root.y += (dy/dist) * speed + Math.cos(root.floatPhase * 1.3) * 0.3
            }
            // mantém dentro da tela
            var maxX = Screen.width - root.width
            var maxY = Screen.height - root.height
            if (root.x < 0) root.x = 0
            if (root.y < 0) root.y = 0
            if (root.x > maxX) root.x = maxX
            if (root.y > maxY) root.y = maxY
        }
    }
    Timer {
        id: replyClear
        interval: 6000
        onTriggered: { root.speaking = false }
    }

    Connections {
        target: matrix
        function onAccentChanged() { root.syncTheme() }
        function onThemeModeChanged() { root.syncTheme() }
        function onMicLevelChanged() { root.mic = matrix.micLevel }
        function onVoiceStateChanged() { root.vState = matrix.voiceState }
        function onVoiceReadyChanged() { root.ready = matrix.voiceReady }
        function onPartialChanged() { root.partial = matrix.partial }
        function onBusyChanged() { root.busy = matrix.busy }
        function onReplyReady(text) { root.speaking = true; replyClear.restart() }
        function onWakeDetected() { root.speaking = false }
        function onHeard(text) { root.speaking = false }
    }

    Canvas {
        id: waveCanvas
        anchors.fill: parent
        onPaint: {
            var ctx = getContext("2d")
            ctx.clearRect(0,0,width,height)
            var cx = width/2, cy = height/2
            var A = Theme.accent
            var ar = Math.round(A.r*255), ag = Math.round(A.g*255), ab = Math.round(A.b*255)
            var B = Theme.accent2
            var br = Math.round(B.r*255), bgc = Math.round(B.g*255), bb = Math.round(B.b*255)
            var active = root.active
            var level = root.mic
            var baseR = Math.min(cx,cy) * 0.40
            var boost = root.vState === "pensando" || root.vState === "executando" ? 1.9 : (root.vState === "falando" ? 1.6 : 1.0)

            for (var i=0; i<4; i++) {
                var ph = root.pulse + i * 0.75
                var r = baseR + 10 + i*7 + Math.sin(ph*1.3) * (active ? (7 + level*16)*boost : 4) + (active ? level*6*boost : 0)
                ctx.beginPath()
                ctx.arc(cx, cy, r, 0, Math.PI*2)
                ctx.strokeStyle = "rgba(" + ar + "," + ag + "," + ab + "," + (active ? (0.34 - i*0.05) : (0.10 - i*0.02)) + ")"
                ctx.lineWidth = active ? 2.0 : 1.2
                ctx.stroke()
            }

            for (var p=0; p<8; p++) {
                var ang = root.pulse * (0.55 + p*0.02) + p * Math.PI/4
                var pr = baseR + 16 + Math.sin(root.pulse*1.1 + p) * (active ? 8 : 5)
                var px = cx + Math.cos(ang) * pr
                var py = cy + Math.sin(ang) * pr
                ctx.beginPath()
                ctx.arc(px, py, active ? 2.0 : 1.3, 0, Math.PI*2)
                ctx.fillStyle = "rgba(" + br + "," + bgc + "," + bb + "," + (active ? 0.65 : 0.28) + ")"
                ctx.fill()
            }

            if (root.vState === "pensando" || root.vState === "executando") {
                for (var q=0; q<2; q++) {
                    var a0 = root.pulse * (q ? -1.6 : 2.4) + q * Math.PI
                    ctx.beginPath()
                    ctx.arc(cx, cy, baseR + 22 + q*8, a0, a0 + Math.PI*0.75)
                    ctx.strokeStyle = "rgba(" + br + "," + bgc + "," + bb + ",0.85)"
                    ctx.lineWidth = 3.2
                    ctx.stroke()
                }
            }

            if (root.vState === "ouvindo") {
                for (var k=0; k<3; k++) {
                    var t2 = ((root.pulse / (Math.PI*2) * 0.9) + k/3) % 1
                    var rr = baseR * (0.95 + t2*0.75)
                    ctx.beginPath()
                    ctx.arc(cx, cy, rr, 0, Math.PI*2)
                    ctx.strokeStyle = "rgba(" + ar + "," + ag + "," + ab + "," + ((1-t2)*(0.30 + level*0.55)) + ")"
                    ctx.lineWidth = 1.6 + level*2.2
                    ctx.stroke()
                }
            }
        }
    }

    MatrixOrb {
        id: orb
        anchors.centerIn: parent
        width: root.orbSize * 0.62
        height: root.orbSize * 0.62
        animate: true
        voiceState: root.vState === "ouvindo" ? "Ouvindo" : (root.vState === "pensando" ? "Pensando" : (root.vState === "executando" || root.busy ? "Executando" : (root.vState === "falando" ? "Falando" : (root.vState === "falha" ? "Falha" : (root.speaking ? "Falando" : "Repouso")))))
        inputLevel: root.mic
        outputLevel: root.speaking || root.vState === "falando" ? 0.9 : 0.0
    }

    MouseArea {
        id: ma
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: Qt.PointingHandCursor
        property point clickPos: Qt.point(0,0)
        onPressed: function(mouse) { clickPos = Qt.point(mouse.x, mouse.y); root.dragging = false }
        onPositionChanged: function(mouse) {
            if (pressed) {
                var dx = mouse.x - clickPos.x
                var dy = mouse.y - clickPos.y
                if (Math.abs(dx) > 3 || Math.abs(dy) > 3) root.dragging = true
                if (root.dragging) {
                    root.x += dx; root.y += dy
                    clickPos = Qt.point(mouse.x, mouse.y)
                    root.targetX = root.x; root.targetY = root.y
                }
            }
        }
        onReleased: function(mouse) {
            if (root.dragging) { root.newTarget() }
            root.dragging = false
        }
        onClicked: function(mouse) {
            if (!root.dragging) {
                if (root.vState === "ouvindo") matrix.disarm()
                else matrix.listen()
            }
        }
        onPressAndHold: Qt.quit()
    }
}
