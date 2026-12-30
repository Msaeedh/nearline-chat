package com.nearline.notificationlab;
import android.app.*;
import android.content.*;
import android.os.Bundle;
import android.widget.TextView;

public final class SetupActivity extends Activity {
    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        TextView view = new TextView(this);
        view.setText("Nearline notification feasibility fixture");
        setContentView(view);
        NotificationManager manager = getSystemService(NotificationManager.class);
        NotificationChannel channel = new NotificationChannel("controls", "Device controls", NotificationManager.IMPORTANCE_LOW);
        channel.setShowBadge(false);
        manager.createNotificationChannel(channel);
        Intent share = new Intent(this, ClipboardActionActivity.class)
            .setAction("com.nearline.notificationlab.SHARE")
            .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_EXCLUDE_FROM_RECENTS | Intent.FLAG_ACTIVITY_NO_HISTORY);
        Intent lock = new Intent(this, LockActionReceiver.class).setAction("com.nearline.notificationlab.LOCK");
        PendingIntent shareAction = PendingIntent.getActivity(this, 1, share, PendingIntent.FLAG_IMMUTABLE | PendingIntent.FLAG_UPDATE_CURRENT);
        PendingIntent lockAction = PendingIntent.getBroadcast(this, 2, lock, PendingIntent.FLAG_IMMUTABLE | PendingIntent.FLAG_UPDATE_CURRENT);
        manager.notify(1, new Notification.Builder(this, "controls")
            .setSmallIcon(android.R.drawable.ic_dialog_info)
            .setContentTitle("Nearline Device controls").setContentText("Fixture PC")
            .setOngoing(true).setShowWhen(false)
            .addAction(new Notification.Action.Builder(null, "Share clipboard", shareAction).build())
            .addAction(new Notification.Action.Builder(null, "Lock other device", lockAction).build())
            .build());
        android.util.Log.i("NearlineActionLab", "CARD_POSTED");
    }
}
