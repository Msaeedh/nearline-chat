package com.saeed.nearlinechat;

public final class NearlineStorageAvailabilityTest {
    private static void must(boolean condition, String scenario) {
        if (!condition) throw new AssertionError(scenario);
    }

    public static void main(String[] args) {
        must(NearlineStorageAvailability.mayStart(true, true, false), "unlocked and awake may start");
        must(!NearlineStorageAvailability.mayStart(true, false, false), "dark display cannot start access");
        must(!NearlineStorageAvailability.mayStart(true, true, true), "lock screen cannot start access");
        must(!NearlineStorageAvailability.mayStart(false, true, false), "before first unlock cannot start access");
        must(NearlineStorageAvailability.mayContinue(true, true, false, false, false),
             "usual unlocked session does not require the dark-display setting");
        must(NearlineStorageAvailability.mayContinue(true, false, true, true, true),
             "consented existing session stays active during ordinary dark-screen keyguard");
        must(!NearlineStorageAvailability.mayContinue(true, true, true, true, true),
             "waking to keyguard stops access");
        must(!NearlineStorageAvailability.mayContinue(false, false, true, true, true),
             "before first user unlock cannot continue");
        must(!NearlineStorageAvailability.mayContinue(true, false, true, false, true),
             "owner opt-in is required");
        must(!NearlineStorageAvailability.mayContinue(true, false, true, true, false),
             "foreground notification is required");
        System.out.println("Android linked-storage display-state policy passed");
    }
}
