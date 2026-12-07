package com.nearline.testsharesender;

import android.app.Activity;
import android.content.ClipData;
import android.content.Intent;
import android.net.Uri;
import android.os.Bundle;

/** Test-only external sender. Only shares one of three built-in fixture URLs. */
public final class ShareActivity extends Activity {
    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        String filename = getIntent().getStringExtra("fixture");
        if (!FixtureProvider.allowed(filename)) {
            finish();
            return;
        }
        Uri uri = Uri.parse("content://com.nearline.testsharesender.files/" + filename);
        Intent share = new Intent(Intent.ACTION_SEND)
            .setClassName("com.saeed.nearlinechat", "com.saeed.nearlinechat.NearlineActivity")
            .setType("application/zip")
            .putExtra(Intent.EXTRA_STREAM, uri)
            .addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
        share.setClipData(ClipData.newRawUri("Nearline test archive", uri));
        startActivity(share);
        finish();
    }
}
