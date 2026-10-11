import QtQuick 6.5


ShaderEffect {
    id: root
    property var uniformValues: ({})

    // Add a watch on the model property if possible,
    // or simply re-apply when uniformValues is set
    onUniformValuesChanged: applyUniforms()

    function applyUniforms() {
        console.log("DEBUG: Applying values:", JSON.stringify(uniformValues));
        for (let key in uniformValues) {
            if (root.hasOwnProperty(key)) {
                root[key] = uniformValues[key];
            }
        }
    }
}