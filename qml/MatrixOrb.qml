import QtQuick 2.15
import "."

Canvas {
    id: orb
    property bool animate: true
    property string voiceState: "Repouso" // Repouso | Ouvindo | Pensando | Executando | Falando | Falha
    property real inputLevel: 0
    property real outputLevel: 0
    property real phase: 0
    property real inclination: 0
    readonly property bool active: voiceState !== "Repouso"
    readonly property real level: voiceState === "Ouvindo" ? inputLevel : (voiceState === "Falando" ? outputLevel : 0)
    readonly property color contour: voiceState === "Falha" ? Theme.err : Theme.accent2

    onPhaseChanged: requestPaint()
    onVoiceStateChanged: requestPaint()
    onLevelChanged: requestPaint()
    onInclinationChanged: requestPaint()
    onWidthChanged: requestPaint()
    onHeightChanged: requestPaint()
    onVisibleChanged: if (visible) requestPaint()
    Connections { target: Theme; function onAccentChanged(){ orb.requestPaint() } function onModeChanged(){ orb.requestPaint() } }

    Timer {
        interval: 45
        repeat: true
        running: orb.animate && orb.visible
        onTriggered: orb.phase = (orb.phase + (orb.voiceState === "Repouso" ? 0.014 : (orb.voiceState === "Executando" || orb.voiceState === "Pensando") ? 0.14 : 0.065) + orb.level * 0.09) % (Math.PI * 2)
    }

    onPaint: {
        const ctx = getContext("2d")
        const x = width / 2, y = height / 2
        const A = Theme.accent, B = Theme.accent2, D = Theme.accentDeep
        const AR = Math.round(A.r*255), AG = Math.round(A.g*255), AB = Math.round(A.b*255)
        const BR = Math.round(B.r*255), BG = Math.round(B.g*255), BB = Math.round(B.b*255)
        const DR = Math.round(D.r*255), DG = Math.round(D.g*255), DB = Math.round(D.b*255)
        const pulse = orb.active ? 1 + Math.sin(orb.phase * 3) * 0.02 : 1
        const r = Math.min(x, y) * 0.82 * pulse
        if (r <= 0) return
        ctx.clearRect(0, 0, width, height)

        // outer orbit
        ctx.beginPath()
        ctx.arc(x, y, r * 1.08, 0, Math.PI * 2)
        ctx.strokeStyle = "rgba(" + AR + "," + AG + "," + AB + ",0.14)"
        ctx.lineWidth = 1
        ctx.stroke()
        const ang = orb.phase * 1.3
        const sx = x + Math.cos(ang) * r * 1.08
        const sy = y + Math.sin(ang) * r * 1.08
        ctx.beginPath()
        ctx.arc(sx, sy, Math.max(1.5, r*0.045), 0, Math.PI * 2)
        ctx.fillStyle = "rgba(" + BR + "," + BG + "," + BB + ",0.95)"
        ctx.fill()

        // glow
        if (orb.active) {
            for (let k = 0; k < 4; k++) {
                const t = ((orb.phase / (Math.PI * 2)) + k / 4) % 1
                const rr = r * (1 + t * 0.22)
                const alpha = (1 - t) * (0.18 + orb.level * 0.5)
                ctx.beginPath()
                ctx.arc(x, y, rr, 0, Math.PI * 2)
                ctx.strokeStyle = "rgba(" + AR + "," + AG + "," + AB + "," + Math.max(0, alpha) + ")"
                ctx.lineWidth = 1.4 + orb.level * 1.6
                ctx.stroke()
            }
        }
        const glow = ctx.createRadialGradient(x, y, r * 0.7, x, y, r * 1.35)
        glow.addColorStop(0, "rgba(" + AR + "," + AG + "," + AB + "," + (0.26 + orb.level * 0.30) + ")")
        glow.addColorStop(1, "rgba(" + AR + "," + AG + "," + AB + ",0)")
        ctx.fillStyle = glow
        ctx.fillRect(0, 0, width, height)

        // core
        ctx.save()
        ctx.beginPath()
        ctx.arc(x, y, r, 0, Math.PI * 2)
        ctx.clip()
        const core = ctx.createRadialGradient(x - r*0.3, y - r*0.6, 0, x, y, r*1.2)
        core.addColorStop(0, "rgba(" + BR + "," + BG + "," + BB + ",0.92)")
        core.addColorStop(0.4, "rgba(" + AR + "," + AG + "," + AB + ",0.78)")
        core.addColorStop(0.72, "rgba(" + DR + "," + DG + "," + DB + ",0.82)")
        core.addColorStop(1, "rgba(" + DR + "," + DG + "," + DB + ",0.92)")
        ctx.fillStyle = core
        ctx.fillRect(0, 0, width, height)

        // ribbons
        const layers = 5
        const steps = 56
        const ribbon = ctx.createLinearGradient(x - r, y, x + r, y)
        ribbon.addColorStop(0, "rgba(" + DR + "," + DG + "," + DB + ",0.10)")
        ribbon.addColorStop(0.54, "rgba(" + BR + "," + BG + "," + BB + ",0.55)")
        ribbon.addColorStop(1, "rgba(" + AR + "," + AG + "," + AB + ",0.14)")
        for (let i = 0; i < layers; i++) {
            const ordinate = u => y + r * (-0.55 + i * 1.1 / (layers - 1))
                + r * (0.14 + orb.level * 0.12) * Math.sin(u * 8.0 + i * 0.7 - phase)
                - (u - 0.5) * r * 0.14 * orb.inclination
            ctx.beginPath()
            for (let j = 0; j <= steps; j++) {
                const u = j / steps
                const px = x - r + 2 * r * u
                if (j === 0) ctx.moveTo(px, ordinate(u)); else ctx.lineTo(px, ordinate(u))
            }
            ctx.strokeStyle = "rgba(" + BR + "," + BG + "," + BB + ",0.75)"
            ctx.lineWidth = Math.max(1, r / 90)
            ctx.stroke()
            for (let j = steps; j >= 0; j--) {
                const u = j / steps
                ctx.lineTo(x - r + 2 * r * u, ordinate(u) + r * 0.18 * Math.sin(Math.PI * u))
            }
            ctx.closePath()
            ctx.fillStyle = ribbon
            ctx.fill()
        }
        ctx.restore()

        // contour
        ctx.beginPath()
        ctx.arc(x, y, r, 0, Math.PI * 2)
        ctx.strokeStyle = orb.contour
        ctx.lineWidth = 1.2
        ctx.stroke()
    }
}
