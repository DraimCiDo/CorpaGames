pragma Singleton
import QtQuick

QtObject {
    readonly property var genres: [
        { id: "action", label: qsTr("Action") }, { id: "adventure", label: qsTr("Adventure") },
        { id: "rpg", label: qsTr("Role-playing") }, { id: "strategy", label: qsTr("Strategy") },
        { id: "simulation", label: qsTr("Simulation") }, { id: "sports", label: qsTr("Sports") },
        { id: "racing", label: qsTr("Racing") }, { id: "puzzle", label: qsTr("Puzzle") },
        { id: "survival", label: qsTr("Survival") }, { id: "horror", label: qsTr("Horror") },
        { id: "platformer", label: qsTr("Platformer") }, { id: "sandbox", label: qsTr("Sandbox") }
    ]
    readonly property var themes: [
        { id: "midnight", label: qsTr("Midnight"), color: "#77cdb9", background: "#203d43" },
        { id: "emerald", label: qsTr("Emerald"), color: "#a4d5ae", background: "#224e3b" },
        { id: "violet", label: qsTr("Amethyst"), color: "#cbb0ff", background: "#403460" },
        { id: "ember", label: qsTr("Sunset"), color: "#ffbc91", background: "#603b37" }
    ]
    function genreName(id) { return genres.find(entry => entry.id === id)?.label || id }
    function theme(id) { return themes.find(entry => entry.id === id) || themes[0] }
}
