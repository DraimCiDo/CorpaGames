import QtQuick
import QtQuick.Layouts

import Arachnel.Core 1.0
import Qcm.Material as MD

Item {
    id: root

    required property var page
    required property int pageMargin

    property alias searchText: catalogSearch.searchText

    function focusSearch() {
        catalogSearch.forceActiveFocus()
    }

    implicitHeight: catalogStickyCol.implicitHeight + MD.Token.spacing.small

    Rectangle {
        anchors.fill: parent
        anchors.topMargin: -MD.Token.spacing.medium
        anchors.leftMargin: -pageMargin
        anchors.rightMargin: -pageMargin
        color: MD.Token.color.surface
    }

    ColumnLayout {
        id: catalogStickyCol
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        spacing: MD.Token.spacing.small

        // v2: the page title and the search share one row.
        RowLayout {
            Layout.fillWidth: true
            spacing: MD.Token.spacing.large

            DisplayTitle {
                text: qsTr("Catalog")
            }

            Item { Layout.fillWidth: true }

        MD.SearchBar {
            id: catalogSearch
            Layout.fillWidth: true
            Layout.maximumWidth: 560
            Layout.alignment: Qt.AlignVCenter

            // Keep results in sync with the field. Enter used to be required, so
            // typing a new query over a failed search left "Found: 0" on screen.
            Timer {
                id: searchDebounce
                interval: 700
                onTriggered: page.applyCatalogSearch(catalogSearch.searchText.trim())
            }

            onAccepted: {
                searchDebounce.stop()
                page.applyCatalogSearch(catalogSearch.searchText.trim())
            }
            onSearchTextChanged: {
                if (!catalogSearch.searchText.length) {
                    searchDebounce.stop()
                    page.applyCatalogSearch("")
                    return
                }
                searchDebounce.restart()
            }

            Connections {
                target: page
                function onSearchQueryChanged() {
                    if (catalogSearch.searchText === page.searchQuery)
                        return
                    // Avoid re-debounce when we push the committed query back.
                    searchDebounce.stop()
                    catalogSearch.searchText = page.searchQuery
                }
            }
        }
        }

        Flow {
            Layout.fillWidth: true
            spacing: MD.Token.spacing.small
            MD.FilterChip {
                text: qsTr("With online fix")
                checkable: false
                checked: Core.catalogTypeFilter === 2
                onClicked: Core.catalogTypeFilter = checked ? -1 : 2
            }
            Repeater {
                model: [
                    { value: 1, label: qsTr("Single-player") },
                    { value: 2, label: qsTr("Multiplayer") },
                    { value: 3, label: qsTr("Co-op") }
                ]
                MD.FilterChip {
                    required property var modelData
                    text: modelData.label
                    checkable: false
                    checked: Core.catalogPlayModeFilter === modelData.value
                    onClicked: Core.catalogPlayModeFilter = checked ? 0 : modelData.value
                }
            }
            MD.Button {
                text: Core.catalogGenreFilter.length ? Core.catalogGenreLabel(Core.catalogGenreFilter) : qsTr("Genre")
                mdState.type: MD.Enum.BtText
                onClicked: genreMenu.open()
                MD.Menu {
                    id: genreMenu
                    y: parent.height
                    height: Math.min(implicitHeight, 420)
                    autoClose: true
                    MD.MenuItem {
                        text: qsTr("All genres")
                        onTriggered: Core.catalogGenreFilter = ""
                    }
                    Repeater {
                        model: Core.availableCatalogGenres
                        MD.MenuItem {
                            required property string modelData
                            text: Core.catalogGenreLabel(modelData)
                            icon.name: Core.catalogGenreFilter === modelData ? MD.Token.icon.check : ""
                            onTriggered: Core.catalogGenreFilter = modelData
                        }
                    }
                }
            }
            MD.Button {
                text: qsTr("All filters")
                mdState.type: MD.Enum.BtText
                icon.name: MD.Token.icon.filter_list
                onClicked: page.openFilterSheet()
            }
            MD.Button {
                visible: Core.catalogActiveFilterCount > 0
                text: qsTr("Reset")
                mdState.type: MD.Enum.BtText
                onClicked: Core.clearCatalogFilters()
            }
        }

        Flow {
            Layout.fillWidth: true
            spacing: MD.Token.spacing.small
            opacity: Core.catalogActiveFilterCount > 0 ? 1 : 0
            visible: opacity > 0.01
            enabled: Core.catalogActiveFilterCount > 0

            Behavior on opacity {
                NumberAnimation {
                    duration: AppMotion.shortDuration
                    easing: AppMotion.emphasizedDecelerate
                }
            }

            MD.FilterChip {
                visible: Core.catalogTypeFilter >= 0
                text: (page.typeFilterLabels[String(Core.catalogTypeFilter)] || qsTr("Type"))
                      + " ×"
                checked: true
                onClicked: Core.catalogTypeFilter = -1
            }

            MD.FilterChip {
                visible: Core.catalogSizeFilter > 0
                text: (page.sizeFilterLabels[String(Core.catalogSizeFilter)] || qsTr("Size"))
                      + " ×"
                checked: true
                onClicked: Core.catalogSizeFilter = 0
            }

            MD.FilterChip {
                visible: Core.catalogRecencyFilter > 0
                text: (page.recencyFilterLabels[String(Core.catalogRecencyFilter)] || qsTr("Added"))
                      + " ×"
                checked: true
                onClicked: Core.catalogRecencyFilter = 0
            }

            MD.FilterChip {
                visible: Core.catalogHasAddonsFilter
                text: qsTr("Has add-ons") + " ×"
                checked: true
                onClicked: Core.catalogHasAddonsFilter = false
            }

            MD.FilterChip {
                visible: Core.catalogGenreFilter.length > 0
                text: Core.catalogGenreLabel(Core.catalogGenreFilter) + " ×"
                checked: true
                onClicked: Core.catalogGenreFilter = ""
            }

            MD.FilterChip {
                visible: Core.catalogPlayModeFilter > 0
                text: (page.playModeFilterLabels[String(Core.catalogPlayModeFilter)] || qsTr("Players"))
                      + " ×"
                checked: true
                onClicked: Core.catalogPlayModeFilter = 0
            }

            Repeater {
                model: Core.hiddenCatalogSourceIds

                MD.FilterChip {
                    required property string modelData
                    text: (Core.sources.nameForId(modelData) || modelData) + " ×"
                    checked: true
                    onClicked: Core.setCatalogSourceHidden(modelData, false)
                }
            }
        }
    }
}
