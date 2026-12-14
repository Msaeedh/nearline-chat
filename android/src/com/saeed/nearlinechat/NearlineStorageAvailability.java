package com.saeed.nearlinechat;

/** Local display-state policy. Peer trust, OS file grants and expiry are checked separately. */
final class NearlineStorageAvailability {
    private NearlineStorageAvailability() {}

    static boolean mayStart(boolean userUnlocked, boolean interactive, boolean locked) {
        return userUnlocked && interactive && !locked;
    }

    static boolean mayContinue(boolean userUnlocked, boolean interactive, boolean locked,
                               boolean ownerAllowsDarkDisplay, boolean foregroundNoticeVisible) {
        if (interactive) return mayStart(userUnlocked, true, locked);
        // Keep only an existing owner-approved session, never a new one.
        return userUnlocked && ownerAllowsDarkDisplay && foregroundNoticeVisible;
    }
}
