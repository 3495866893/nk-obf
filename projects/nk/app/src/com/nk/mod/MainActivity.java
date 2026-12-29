package com.nk.mod;

import android.app.Activity;
import android.graphics.Color;
import android.graphics.Typeface;
import android.os.Bundle;
import android.util.TypedValue;
import android.view.Gravity;
import android.view.ViewGroup;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

public class MainActivity extends Activity {
    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);

        ScrollView scroll = new ScrollView(this);
        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setPadding(dp(24), dp(28), dp(24), dp(24));
        root.setBackgroundColor(Color.parseColor("#FF0E1116"));

        TextView title = text("NK", 30, Color.parseColor("#FF00E5A0"), true);
        root.addView(title);

        TextView subtitle = text("Minecraft in-game module  ·  v0.1.20  ·  ImGui / TextureView", 12, Color.parseColor("#FF8A94A6"), false);
        subtitle.setPadding(0, dp(2), 0, dp(18));
        root.addView(subtitle);

        String nativeStatus;
        try {
            System.loadLibrary("nk");
            nativeStatus = "C++ core: OK (ping=0x" + Integer.toHexString(NativeBridge.ping()) + ")";
        } catch (Throwable throwable) {
            nativeStatus = "C++ core: 不可用 (" + throwable + ")";
        }

        TextView status = text(nativeStatus, 12, Color.parseColor("#FFD6E0EA"), false);
        status.setPadding(0, 0, 0, dp(14));
        root.addView(status);

        TextView info = text(
                "使用方式\n\n"
                        + "1. 在 LSPosed 中启用 NK 模块。\n"
                        + "2. 作用域勾选 我的世界（com.netease.x19）。\n"
                        + "3. 启动游戏，右上角会出现 NK 悬浮球。\n"
                        + "4. 点击悬浮球打开菜单。\n\n"
                        + "当前版本已包含 Xposed 注入、游戏内透明 TextureView、VK 风格的 ImGui 菜单和 C++ 原生核心；"
                        + "Aimbot / KillAura / ESP 等游戏侧功能正在接入。",
                13, Color.parseColor("#FFB7C2CF"), false);
        info.setLineSpacing(dp(3), 1.0f);
        root.addView(info);

        scroll.addView(root, new ScrollView.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        setContentView(scroll);
    }

    private TextView text(String value, float sizeSp, int color, boolean bold) {
        TextView view = new TextView(this);
        view.setText(value);
        view.setTextSize(TypedValue.COMPLEX_UNIT_SP, sizeSp);
        view.setTextColor(color);
        if (bold) view.setTypeface(Typeface.DEFAULT_BOLD);
        return view;
    }

    private int dp(int value) {
        return (int) (getResources().getDisplayMetrics().density * value + 0.5f);
    }
}
