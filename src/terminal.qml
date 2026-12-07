import QtQuick 2.2
import QMLTermWidget 1.0

// Terminal osadzony pod lista plikow. Parametry ustawia TerminalWidget
// przez wlasciwosci kontekstu: startDir, shellProg, shellArgs, schemeName,
// fontFamily, fontSize.
QMLTermWidget {
    id: terminal
    objectName: "terminal"
    anchors.fill: parent
    font.family: fontFamily
    font.pointSize: fontSize
    colorScheme: schemeName
    antialiasText: true
    blinkingCursor: true

    session: QMLTermSession {
        id: mainsession
        objectName: "session"
        initialWorkingDirectory: startDir
    }

    QMLTermScrollbar {
        terminal: terminal
        width: 8
        Rectangle {
            anchors.fill: parent
            color: "white"
            opacity: 0.35
            radius: width / 2
        }
    }

    Component.onCompleted: {
        if (shellProg !== "") {
            mainsession.shellProgram = shellProg;
            mainsession.shellProgramArgs = shellArgs;
        }
        mainsession.startShellProgram();
        forceActiveFocus();
    }
}
