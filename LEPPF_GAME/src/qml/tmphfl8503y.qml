import QtQuick 6.5
ShaderEffect {
    property Item source: null
    fragmentShader: "file:///C:/Users/james/PycharmProjects/LEPP/new_attempt/TRANSFORMATIONS/warp.qsb"
    property real innerRadius: 0.2
    property real outerRadius: 0.5
    property real ratio: 1.0
}