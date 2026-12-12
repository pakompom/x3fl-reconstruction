package org.x3reconstructed.game;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.SharedPreferences;
import android.content.Intent;
import android.content.res.ColorStateList;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.net.Uri;
import android.os.Bundle;
import android.text.format.Formatter;
import android.view.Gravity;
import android.view.View;
import android.view.WindowManager;
import android.widget.Button;
import android.widget.CheckBox;
import android.widget.RadioButton;
import android.widget.RadioGroup;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.ScrollView;
import android.widget.TextView;

import java.io.File;
import java.io.IOException;
import java.io.InterruptedIOException;

public final class LauncherActivity extends Activity {
    private static final int PICK_GAME = 1;
    private static final int STEEL = 0xffb3cde9;
    private static final int LIGHT = 0xffedfbff;
    private static final int MUTED = 0xffadcad9;

    private File game;
    private TextView title, description;
    private RadioGroup editions;
    private Edition selected;
    private ProgressBar bar;
    private Button action, controls, graphics;
    private Thread worker;
    private String error;

    private enum Edition {
        TC("tc", "Terran Conflict", ""),
        AP("ap", "Albion Prelude", "addon"),
        FL("fl", "Farnham’s Legacy", "addon2");

        final String code, title, folder;

        Edition(String code, String title, String folder) {
            this.code = code;
            this.title = title;
            this.folder = folder;
        }
    }

    private int dp(int size) {
        return Math.round(size * getResources().getDisplayMetrics().density);
    }

    private TextView label(LinearLayout parent, int size, int color, int bottom) {
        TextView view = new TextView(this);
        view.setTextSize(size);
        view.setTextColor(color);
        view.setPadding(0, 0, 0, dp(bottom));
        view.setMaxWidth(dp(490));
        view.setLineSpacing(dp(2), 1f);
        parent.addView(view);
        return view;
    }

    @Override
    public void onCreate(Bundle state) {
        super.onCreate(state);
        File files = getExternalFilesDir(null);
        game = new File(files != null ? files : getFilesDir(), "game");

        ScrollView scroll = new ScrollView(this);
        scroll.setFillViewport(true);
        scroll.setBackground(new GradientDrawable(GradientDrawable.Orientation.BL_TR,
                new int[] {0xff080b15, 0xff121b2c, 0xff2b3f5b}));
        LinearLayout panel = new LinearLayout(this);
        panel.setOrientation(LinearLayout.VERTICAL);
        panel.setGravity(Gravity.CENTER_VERTICAL);
        panel.setPadding(dp(56), dp(28), dp(56), dp(28));
        scroll.addView(panel);
        TextView brand = label(panel, 13, STEEL, 8);
        brand.setLetterSpacing(0.18f);
        brand.setTypeface(Typeface.DEFAULT_BOLD);
        brand.setText("X3   /   RECONSTRUCTED");
        title = label(panel, 32, LIGHT, 12);
        title.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
        editions = new RadioGroup(this);
        editions.setOrientation(RadioGroup.HORIZONTAL);
        editions.setPadding(0, 0, 0, dp(12));
        panel.addView(editions);
        description = label(panel, 16, MUTED, 16);
        bar = new ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal);
        bar.setProgressTintList(ColorStateList.valueOf(STEEL));
        bar.setIndeterminateTintList(ColorStateList.valueOf(STEEL));
        panel.addView(bar, LinearLayout.LayoutParams.MATCH_PARENT, dp(24));
        action = new Button(this);
        action.setAllCaps(false);
        action.setMinWidth(dp(174));
        action.setMinHeight(dp(56));
        action.setBackgroundTintList(ColorStateList.valueOf(STEEL));
        action.setTextColor(0xff061d30);
        LinearLayout row = new LinearLayout(this);
        panel.addView(row);
        row.addView(action);
        controls = settingsButton(row, "Touch controls", v -> showControls());
        graphics = settingsButton(row, "Graphics", v -> showGraphics());
        setContentView(scroll);
    }

    private Button settingsButton(LinearLayout row, String name, View.OnClickListener open) {
        Button button = new Button(this);
        button.setAllCaps(false);
        button.setText(name);
        button.setTextColor(LIGHT);
        button.setMinHeight(dp(56));
        button.setMinWidth(dp(126));
        button.setBackgroundTintList(ColorStateList.valueOf(0xff30445e));
        button.setOnClickListener(open);
        row.addView(button);
        return button;
    }

    @Override
    protected void onResume() {
        super.onResume();
        if (worker == null) {
            showHome();
        }
    }

    private RadioGroup choices(LinearLayout panel, int current, boolean horizontal, String... names) {
        RadioGroup group = new RadioGroup(this);
        group.setOrientation(horizontal ? RadioGroup.HORIZONTAL : RadioGroup.VERTICAL);
        for (String name : names) {
            RadioButton button = new RadioButton(this);
            button.setId(View.generateViewId());
            button.setText(name);
            button.setMinHeight(dp(48));
            button.setMinWidth(dp(84));
            group.addView(button);
        }
        group.check(group.getChildAt(current).getId());
        panel.addView(group);
        return group;
    }

    private static int selection(RadioGroup group) {
        return group.indexOfChild(group.findViewById(group.getCheckedRadioButtonId()));
    }

    private void showGraphics() {
        SharedPreferences prefs = getSharedPreferences("graphics", MODE_PRIVATE);
        LinearLayout panel = new LinearLayout(this);
        panel.setOrientation(LinearLayout.VERTICAL);
        panel.setPadding(dp(20), dp(10), dp(20), dp(8));
        label(panel, 15, STEEL, 2).setText("Resolution and game interface");
        RadioGroup mode = choices(panel, prefs.getInt("mode", 0), false,
                "Native · Large HUD", "Native · Small HUD (1:1)", "Reduced · Large HUD");
        label(panel, 15, STEEL, 2).setText("Anti-aliasing (MSAA)");
        RadioGroup aa = choices(panel, prefs.getInt("aa", 2), true, "Off", "2×", "4×");
        label(panel, 15, STEEL, 2).setText("Anisotropic filtering");
        RadioGroup af = choices(panel, prefs.getInt("af", 3), true, "Off", "2×", "4×", "8×");
        label(panel, 13, MUTED, 2).setText("Higher settings use more power. MSAA falls back to a " +
                "supported level. Touch controls stay at screen resolution." +
                (selected == Edition.FL ? " Choose Large HUD for the enlarged flight sidebar." : ""));
        ScrollView scroll = new ScrollView(this);
        scroll.addView(panel);
        new AlertDialog.Builder(this).setTitle("Graphics").setView(scroll)
                .setNegativeButton("Cancel", null)
                .setPositiveButton("Apply", (dialog, button) -> prefs.edit()
                        .putInt("mode", selection(mode)).putInt("aa", selection(aa))
                        .putInt("af", selection(af)).apply()).show();
    }

    private void showControls() {
        SharedPreferences prefs = getSharedPreferences("controls", MODE_PRIVATE);
        LinearLayout panel = new LinearLayout(this);
        panel.setOrientation(LinearLayout.VERTICAL);
        panel.setPadding(dp(20), dp(6), dp(20), dp(6));
        int current = prefs.getInt("size", 100);
        RadioGroup sizes = choices(panel, current == 85 ? 0 : current == 115 ? 2 : 1, false,
                "Compact", "Standard", "Large");
        CheckBox sidebar = new CheckBox(this);
        sidebar.setText("Enlarge flight sidebar");
        sidebar.setChecked(prefs.getBoolean("sidebar", true));
        sidebar.setMinHeight(dp(48));
        if (selected == Edition.FL) {
            panel.addView(sidebar);
        }
        ScrollView scroll = new ScrollView(this);
        scroll.addView(panel);
        new AlertDialog.Builder(this).setTitle("Touch controls").setView(scroll)
                .setNegativeButton("Cancel", null)
                .setPositiveButton("Apply", (dialog, button) -> {
                    int size = new int[] {85, 100, 115}[selection(sizes)];
                    prefs.edit().putInt("size", size).putBoolean("sidebar", sidebar.isChecked()).apply();
                }).show();
    }

    private void showEditions() {
        SharedPreferences prefs = getSharedPreferences("launcher", MODE_PRIVATE);
        String saved = prefs.getString("edition", "");
        editions.setOnCheckedChangeListener(null);
        editions.clearCheck();
        editions.removeAllViews();
        int choice = -1;
        for (Edition edition : Edition.values()) {
            if (edition != Edition.TC && !GameImport.hasCatalog(new File(game, edition.folder))) {
                continue;
            }
            RadioButton button = new RadioButton(this);
            button.setId(View.generateViewId());
            button.setTag(edition);
            button.setText("X3" + edition.name());
            button.setContentDescription(edition.title);
            button.setTextColor(LIGHT);
            button.setButtonTintList(ColorStateList.valueOf(STEEL));
            button.setMinHeight(dp(48));
            button.setMinWidth(dp(104));
            editions.addView(button);
            if (edition.code.equals(saved)) {
                choice = editions.getChildCount() - 1;
            }
        }
        // Fall back to the latest installed edition when the saved one is unavailable.
        View initial = editions.getChildAt(choice < 0 ? editions.getChildCount() - 1 : choice);
        selected = (Edition) initial.getTag();
        title.setText(selected.title);
        editions.check(initial.getId());
        editions.setVisibility(editions.getChildCount() > 1 ? View.VISIBLE : View.GONE);
        editions.setOnCheckedChangeListener((group, id) -> {
            selected = (Edition) group.findViewById(id).getTag();
            title.setText(selected.title);
            prefs.edit().putString("edition", selected.code).apply();
        });
    }

    private void showHome() {
        boolean installed = GameImport.hasCatalog(game);
        controls.setVisibility(installed ? View.VISIBLE : View.GONE);
        graphics.setVisibility(installed ? View.VISIBLE : View.GONE);
        editions.setVisibility(View.GONE);
        bar.setVisibility(View.GONE);
        action.setEnabled(true);
        getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        if (installed) {
            showEditions();
            description.setTextColor(MUTED);
            description.setText("Steer on the right, strafe on the left. Drag from FIRE to steer while firing. " +
                    "Hold MAP for the galaxy map.\n\nHold UI or FLY to hide controls. Tap SHOW to restore them.");
            action.setText("Play");
            action.setOnClickListener(v -> {
                action.setEnabled(false);
                startActivity(new Intent(this, GameActivity.class).putExtra("edition", selected.code));
            });
        } else if (game.exists()) {
            title.setText("Incomplete game folder");
            description.setTextColor(MUTED);
            description.setText("Finish copying the game to " + game + " or move that folder to import a new copy.");
            action.setText("Check again");
            action.setOnClickListener(v -> showHome());
        } else {
            title.setText("Import your game");
            description.setTextColor(error == null ? MUTED : 0xffffb365);
            description.setText(error != null ? error : "Choose the X3 Terran Conflict folder containing " +
                    "01.cat and 01.dat. Include addon for Albion Prelude and addon2 for Farnham’s Legacy. " +
                    "The app copies the game data to this device.");
            action.setText("Choose folder");
            action.setOnClickListener(v -> startActivityForResult(new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE)
                    .putExtra(Intent.EXTRA_LOCAL_ONLY, true), PICK_GAME));
        }
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (requestCode != PICK_GAME || resultCode != RESULT_OK || data == null || data.getData() == null) {
            return;
        }
        Uri tree = data.getData();
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        title.setText("Copying game data");
        description.setTextColor(MUTED);
        description.setText("Checking files…");
        bar.setVisibility(View.VISIBLE);
        bar.setIndeterminate(true);
        action.setText("Cancel");
        action.setOnClickListener(v -> {
            action.setEnabled(false);
            worker.interrupt();
        });
        worker = new Thread(() -> {
            String failure = null;
            try {
                new GameImport(getContentResolver(), tree).copy(game, (file, copied, total) ->
                        runOnUiThread(() -> showProgress(file, copied, total)));
            } catch (InterruptedIOException cancelled) {
                // Return to the import screen.
            } catch (IOException | RuntimeException e) {
                failure = "Couldn’t import the game. " + e.getMessage();
            }
            String result = failure;
            runOnUiThread(() -> {
                worker = null;
                error = result;
                if (!isDestroyed()) {
                    showHome();
                }
            });
        }, "X3 import");
        worker.start();
    }

    private void showProgress(String file, long copied, long total) {
        String amount = Formatter.formatFileSize(this, copied);
        if (total > 0) {
            bar.setIndeterminate(false);
            bar.setProgress(Math.round(copied * 100f / total));
            amount += " of " + Formatter.formatFileSize(this, total);
        }
        description.setText(amount + "  ·  " + file);
    }

    @Override
    protected void onDestroy() {
        if (worker != null) {
            worker.interrupt();
        }
        super.onDestroy();
    }
}
