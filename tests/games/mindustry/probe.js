(function() {
    if(Vars.headless) return;
var qaName = "CorpaQA_" + String(java.lang.System.getProperty("corpagames.qa.role", "A"));
var qaEvents = Packages.arc.Events;
var qaTypes = Packages.mindustry.game.EventType;
qaEvents.on(qaTypes.ClientLoadEvent, cons(function() {
    Core.settings.put("name", qaName);
    Vars.player.name = qaName;
    print("CORPA_CLIENT_READY " + qaName);
    Time.run(120, run(function() { Vars.ui.join.connect("127.0.0.1", 16567); }));
}));
qaEvents.on(qaTypes.WorldLoadEvent, cons(function() {
    Time.run(180, run(function() {
        if(Vars.net.client()) {
            Call.sendChatMessage("CORPA_QA_JOINED " + qaName);
            qaReport();
        }
    }));
}));
function qaReport() {
    if(Vars.net.client() && Vars.state.isGame()) {
        var names = [];
        Groups.player.each(cons(function(p) { names.push(p.name); }));
        print("CORPA_STATE " + qaName + " players=" + Groups.player.size() + " names=" + names.join(",") + " tile=" + Vars.world.tile(Vars.player.core().tileX()+4, Vars.player.core().tileY()).block().name);
    }
    Time.run(120, run(qaReport));
}

qaEvents.on(qaTypes.PlayerChatEvent, cons(function(event) {
    print("CORPA_CHAT " + qaName + " sender=" + event.player.name + " message=" + event.message);
}));
qaEvents.on(qaTypes.WorldLoadEvent, cons(function() {
    Time.run(qaName === "CorpaQA_A" ? 360 : 900, run(function() {
        var core = Vars.player.core();
        var x = core.tileX()+4, y = core.tileY();
        var plan;
        if(qaName === "CorpaQA_A") {
            plan = new Packages.mindustry.entities.units.BuildPlan(x,y,0,Blocks.copperWall);
            print("CORPA_BUILD_REQUEST " + x + "," + y);
        } else {
            if(Vars.world.tile(x,y).block() !== Blocks.copperWall) {
                print("CORPA_REMOVE_SKIPPED missing wall");
                return;
            }
            plan = new Packages.mindustry.entities.units.BuildPlan(x,y);
            print("CORPA_REMOVE_REQUEST " + x + "," + y);
        }
        Vars.player.unit().addBuild(plan);
    }));
}));

})();
