// Multiplayer screens: menu, server browser and lobby (reachable only when kMultiplayerEnabled is true).
// Included at the end of hud.cpp so it shares the UI palette and drawing helpers.

namespace game {

namespace {

enum MpMenuRow : int {
    MpRowName = 0,
    MpRowServerBrowser,
    MpRowCreateOnline,
    MpRowCreateLan,
    MpRowLanIp,
    MpRowJoinLan,
    MpRowBack,
    MpRowCount
};

enum LobbyRow : int {
    LobRowLeave = 0,
    LobRowMyVehicle,
    LobRowVoice,
    LobRowFormat,
    LobRowCity,
    LobRowAmbiance,
    LobRowTime,
    LobRowKills,
    LobRowFuncDmg,
    LobRowBots,
    LobRowDifficulty,
    LobRowStartOrReady,
    LobRowCount
};

bool PasteIntoText(std::string& target, size_t maxLen) {
    const char* clip = GetClipboardText();
    if (!clip || !clip[0]) return false;
    target.clear();
    for (const char* p = clip; *p && target.size() < maxLen; ++p) {
        unsigned char c = static_cast<unsigned char>(*p);
        if (c >= 32 && c <= 126 && c != '=') target.push_back(static_cast<char>(c));
    }
    return !target.empty();
}

void HandleTextEdit(std::string& target, size_t maxLen) {
    if ((IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL)) && IsKeyPressed(KEY_V)) {
        PasteIntoText(target, maxLen);
        while (GetCharPressed() > 0) {}
        return;
    }
    if (IsKeyPressed(KEY_DELETE)) { target.clear(); return; }
    if ((IsKeyPressed(KEY_BACKSPACE) || IsKeyPressedRepeat(KEY_BACKSPACE)) && !target.empty()) {
        target.pop_back();
    }
    int ch = GetCharPressed();
    while (ch > 0) {
        if (target.size() < maxLen && ch >= 32 && ch <= 126 && ch != '=') {
            target.push_back(static_cast<char>(ch));
        }
        ch = GetCharPressed();
    }
}

struct MpLayout {
    UiMetrics m;
    float bx, by, bw, bh;
    float statusY, statusH;
    float listY, rowStep, rowH;
};

MpLayout ComputeMpLayout() {
    MpLayout M{};
    M.m = ComputeUiMetrics();
    const float sc = M.m.scale;
    M.bw = std::min(std::round(780.0f * sc), M.m.sw - 48.0f);
    M.bh = std::min(std::round(530.0f * sc), M.m.sh - 44.0f);
    M.bx = (M.m.sw - M.bw) * 0.5f;
    M.by = (M.m.sh - M.bh) * 0.5f;
    M.statusY = M.by + std::round(56.0f * sc);
    M.statusH = std::round(42.0f * sc);
    M.listY   = M.statusY + M.statusH + std::round(16.0f * sc);
    const float avail = std::max(220.0f, (M.by + M.bh - std::round(36.0f * sc)) - M.listY);
    M.rowStep = avail / static_cast<float>(MpRowCount);
    M.rowH    = std::max(28.0f, M.rowStep - 6.0f);
    return M;
}

Rectangle MpInlineBtnRect(const MpLayout& M, float ry) {
    float w = std::round(82.0f * M.m.scale);
    float h = std::max(22.0f, M.rowH - 10.0f);
    return Rectangle{ M.bx + M.bw - 36.0f - w, ry + (M.rowH - h) * 0.5f, w, h };
}

} // namespace

MenuAction HudAndMenus::UpdateMultiplayerMenu(const ControlInput& input, Settings& s,
                                              const NetSession& net, bool& outClickSfx) {
    outClickSfx = false;
    if (mpIdx_ < 0 || mpIdx_ >= MpRowCount) mpIdx_ = MpRowServerBrowser;

    const bool onTextField = (mpIdx_ == MpRowName || mpIdx_ == MpRowLanIp);
    const bool gp = IsGamepadAvailable(0);

    // Preserve strict keyboard typing isolation on text fields (W/Z/S/A/Q/D/Space/Backspace remain typeable!)
    const bool backPressed = onTextField
        ? (IsKeyPressed(KEY_ESCAPE) || (gp && IsGamepadButtonPressed(0, GAMEPAD_BUTTON_RIGHT_FACE_RIGHT)))
        : input.menuBack;
    const bool upPressed = onTextField
        ? (IsKeyPressed(KEY_UP) || (gp && IsGamepadButtonPressed(0, GAMEPAD_BUTTON_LEFT_FACE_UP)))
        : input.menuUp;
    const bool downPressed = onTextField
        ? (IsKeyPressed(KEY_DOWN) || (gp && IsGamepadButtonPressed(0, GAMEPAD_BUTTON_LEFT_FACE_DOWN)))
        : input.menuDown;
    bool confirm = onTextField
        ? (IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_KP_ENTER) ||
           (gp && (IsGamepadButtonPressed(0, GAMEPAD_BUTTON_RIGHT_FACE_DOWN) ||
                   IsGamepadButtonPressed(0, GAMEPAD_BUTTON_MIDDLE_RIGHT))))
        : input.menuConfirm;

    if (backPressed) {
        while (GetCharPressed() > 0) {}
        outClickSfx = true;
        return MenuAction::ReturnToMenu;
    }

    if (mpIdx_ == MpRowName) {
        std::string tmp(s.playerName);
        std::string before = tmp;
        HandleTextEdit(tmp, 14);
        if (tmp != before) std::snprintf(s.playerName, sizeof(s.playerName), "%s", tmp.c_str());
    } else if (mpIdx_ == MpRowLanIp) {
        HandleTextEdit(lanIpInput_, 21);
    } else {
        while (GetCharPressed() > 0) {}
    }

    if (upPressed)   { mpIdx_ = (mpIdx_ - 1 + MpRowCount) % MpRowCount; outClickSfx = true; }
    if (downPressed) { mpIdx_ = (mpIdx_ + 1) % MpRowCount; outClickSfx = true; }

    const MpLayout M = ComputeMpLayout();
    const Vector2 mp = GetMousePosition();
    const bool click = IsMouseButtonPressed(MOUSE_BUTTON_LEFT);

    Rectangle retryBtn{ M.bx + M.bw - std::round(176.0f * M.m.scale), M.statusY + 6.0f,
                        std::round(142.0f * M.m.scale), M.statusH - 12.0f };
    if (click && CheckCollisionPointRec(mp, retryBtn) && !net.IsEosLoggedIn()) {
        outClickSfx = true;
        return MenuAction::MpRetryEos;
    }

    for (int i = 0; i < MpRowCount; ++i) {
        float ry = M.listY + static_cast<float>(i) * M.rowStep;
        Rectangle r{ M.bx + 26.0f, ry, M.bw - 52.0f, M.rowH };
        if (!CheckCollisionPointRec(mp, r)) continue;
        if (GetMouseDelta().x != 0.0f || GetMouseDelta().y != 0.0f) mpIdx_ = i;
        if (click) {
            mpIdx_ = i;
            outClickSfx = true;
            if (i == MpRowName && CheckCollisionPointRec(mp, MpInlineBtnRect(M, ry))) {
                s.playerName[0] = '\0';
                return MenuAction::None;
            }
            if (i == MpRowLanIp && CheckCollisionPointRec(mp, MpInlineBtnRect(M, ry))) {
                lanIpInput_.clear();
                return MenuAction::None;
            }
            if (i == MpRowName || i == MpRowLanIp) return MenuAction::None;
            confirm = true;
        }
    }

    if (confirm) {
        outClickSfx = true;
        switch (mpIdx_) {
            case MpRowName:          mpIdx_ = MpRowServerBrowser; return MenuAction::None;
            case MpRowServerBrowser: return MenuAction::MpOpenBrowser;
            case MpRowCreateOnline:  return MenuAction::MpCreateOnline;
            case MpRowCreateLan:     return MenuAction::MpCreateLan;
            case MpRowLanIp:
            case MpRowJoinLan:
                std::snprintf(s.lastLanIp, sizeof(s.lastLanIp), "%s", lanIpInput_.c_str());
                return MenuAction::MpJoinLan;
            case MpRowBack:          return MenuAction::ReturnToMenu;
            default: break;
        }
    }
    return MenuAction::None;
}

void HudAndMenus::DrawMultiplayerMenu(const Settings& s, const NetSession& net) const {
    const MpLayout M = ComputeMpLayout();
    const float sc = M.m.scale;
    const float fade = overlayFade_;
    const Vector2 mouse = GetMousePosition();
    const bool blinkOn = (std::fmod(GetTime(), 0.9) < 0.5);

    DrawRectangle(0, 0, static_cast<int>(M.m.sw), static_cast<int>(M.m.sh), WithAlpha(kUi.bgBackdrop, fade));
    DrawGlassCard({ M.bx, M.by, M.bw, M.bh }, 0.04f, kUi.bgDeep,
                  Color{ kUi.emerald.r, kUi.emerald.g, kUi.emerald.b, 195 },
                  kUi.emerald, true, fade, true);

    DrawTextFitted("MULTIJOUEUR EN LIGNE & LAN", static_cast<int>(M.bx + 26.0f), static_cast<int>(M.by + std::round(16.0f * sc)),
                   static_cast<int>(M.bw - 52.0f), std::clamp(static_cast<int>(std::round(26.0f * sc)), 20, 34),
                   15, kUi.emerald, true, 2, fade);

    // Status bar
    Color dotCol = net.IsEosLoggedIn() ? kUi.success
                 : (net.GetState() == NetConnState::Initializing ? kUi.warning : kUi.danger);
    DrawGlassCard({ M.bx + 26.0f, M.statusY, M.bw - 52.0f, M.statusH }, 0.22f, kUi.bgSubCard,
                  Color{ dotCol.r, dotCol.g, dotCol.b, 130 }, dotCol, false, fade, false);
    DrawCircle(static_cast<int>(M.bx + 44.0f), static_cast<int>(M.statusY + M.statusH * 0.5f), 5.5f, WithAlpha(dotCol, fade));
    DrawTextFitted(net.GetStatusMessage().c_str(), static_cast<int>(M.bx + 58.0f),
                   static_cast<int>(M.statusY + (M.statusH - 15.0f) * 0.5f),
                   static_cast<int>(M.bw - (net.IsEosLoggedIn() ? 86.0f : 235.0f)),
                   std::clamp(static_cast<int>(std::round(14.5f * sc)), 12, 18), 10, dotCol, false, 0, fade);

    if (!net.IsEosLoggedIn()) {
        Rectangle retryBtn{ M.bx + M.bw - std::round(176.0f * sc), M.statusY + 6.0f,
                            std::round(142.0f * sc), M.statusH - 12.0f };
        bool hov = CheckCollisionPointRec(mouse, retryBtn);
        DrawPillBadge(retryBtn, "Reconnecter EOS", std::clamp(static_cast<int>(std::round(12.5f * sc)), 10, 15),
                      hov ? kUi.info : Color{ 28, 76, 138, 225 }, kUi.info, hov ? kUi.bgDeep : WHITE, fade);
    }

    const int rowF = std::clamp(static_cast<int>(std::round(15.5f * sc)), 12, 19);
    const char* curName = (mpIdx_ == MpRowName && blinkOn) ? "|" : "";
    const char* curIp   = (mpIdx_ == MpRowLanIp && blinkOn) ? "|" : "";

    char rows[MpRowCount][112];
    std::snprintf(rows[MpRowName],          sizeof(rows[MpRowName]),          "MON PSEUDO   :   %s%s", s.playerName, curName);
    std::snprintf(rows[MpRowServerBrowser], sizeof(rows[MpRowServerBrowser]), "NAVIGATEUR DE SERVEURS  (EN LIGNE & LAN)");
    std::snprintf(rows[MpRowCreateOnline],  sizeof(rows[MpRowCreateOnline]),  "CREER UNE PARTIE EN LIGNE  (Publique dans le navigateur)");
    std::snprintf(rows[MpRowCreateLan],     sizeof(rows[MpRowCreateLan]),     "HEBERGER EN LAN DIRECT  (UDP port %u)", static_cast<unsigned>(kNet.lanDefaultPort));
    std::snprintf(rows[MpRowLanIp],         sizeof(rows[MpRowLanIp]),         "IP HOTE LAN  :   %s%s", lanIpInput_.c_str(), curIp);
    std::snprintf(rows[MpRowJoinLan],       sizeof(rows[MpRowJoinLan]),       "REJOINDRE EN LAN DIRECT");
    std::snprintf(rows[MpRowBack],          sizeof(rows[MpRowBack]),          "<<  RETOUR AU MENU PRINCIPAL");

    for (int i = 0; i < MpRowCount; ++i) {
        bool sel = (i == mpIdx_);
        bool isField = (i == MpRowName || i == MpRowLanIp);
        float ry = M.listY + static_cast<float>(i) * M.rowStep;
        Rectangle r{ M.bx + 26.0f, ry, M.bw - 52.0f, M.rowH };
        bool hov = CheckCollisionPointRec(mouse, r);

        Color ac = isField ? kUi.info
                 : (i == MpRowServerBrowser) ? kUi.info
                 : (i == MpRowCreateOnline) ? kUi.emerald
                 : (i == MpRowBack) ? kUi.danger : kUi.blue;
        Color bg = sel ? Color{ ac.r, ac.g, ac.b, static_cast<unsigned char>(isField ? 52 : 76) }
                 : (hov ? kUi.bgRowHover : (isField ? Color{ 16, 26, 44, 215 } : kUi.bgRow));
        DrawRectangleRounded(r, 0.22f, 5, WithAlpha(bg, fade));
        DrawRectangleRoundedLinesEx(r, 0.22f, 5, sel ? 1.4f : 1.0f,
                                    WithAlpha(sel ? ac : (isField ? kUi.borderBright : kUi.borderSubtle), fade));
        if (sel) {
            DrawRectangleRounded({ r.x, r.y + 3.0f, 3.5f, r.height - 6.0f }, 0.5f, 4, WithAlpha(ac, fade));
        }

        int maxW = static_cast<int>(r.width - (isField ? 116.0f : 28.0f));
        DrawTextFitted(rows[i], static_cast<int>(r.x + 16.0f), static_cast<int>(r.y + (r.height - static_cast<float>(rowF)) * 0.5f),
                       maxW, rowF, 11, sel ? WHITE : (i == MpRowBack ? Color{ 255, 142, 142, 255 } : kUi.textPrimary), sel, 1, fade);

        if (isField) {
            Rectangle clrBtn = MpInlineBtnRect(M, ry);
            bool cHov = CheckCollisionPointRec(mouse, clrBtn);
            DrawPillBadge(clrBtn, "Effacer", std::clamp(static_cast<int>(std::round(12.0f * sc)), 10, 14),
                          cHov ? kUi.danger : Color{ 74, 34, 46, 220 },
                          cHov ? WHITE : Color{ 224, 96, 108, 175 }, WHITE, fade);
        }
    }

    DrawTextFitted("Fleches Haut/Bas : Changer de ligne  |  Saisie libre sur Pseudo / IP  |  Echap : Retour",
                   static_cast<int>(M.bx + 26.0f), static_cast<int>(M.by + M.bh - std::round(24.0f * sc)),
                   static_cast<int>(M.bw - 52.0f), std::clamp(static_cast<int>(std::round(12.5f * sc)), 10, 15),
                   9, kUi.textMuted, false, 0, fade);
}

namespace {

Color PingColor(int pingMs) {
    if (pingMs < 50)   return kUi.success;
    if (pingMs <= 120) return kUi.warning;
    return kUi.danger;
}

struct BrowserLayout {
    UiMetrics m;
    float bx, by, bw, bh;
    float leftW, rightX, rightW;
    float listY, rowH, rowGap;
    Rectangle refreshBtn, backBtn, joinBigBtn;
};

BrowserLayout ComputeBrowserLayout() {
    BrowserLayout B{};
    B.m = ComputeUiMetrics();
    const float sc = B.m.scale;
    B.bw = std::min(std::round(1140.0f * sc), B.m.sw - 40.0f);
    B.bh = std::min(std::round(620.0f * sc),  B.m.sh - 40.0f);
    B.bx = (B.m.sw - B.bw) * 0.5f;
    B.by = (B.m.sh - B.bh) * 0.5f;
    B.leftW  = std::round(B.bw * 0.63f);
    B.rightX = B.bx + B.leftW + 16.0f;
    B.rightW = B.bw - B.leftW - 38.0f;
    B.listY  = B.by + std::round(126.0f * sc);
    const float listAvail = std::max(240.0f, (B.by + B.bh - std::round(58.0f * sc)) - B.listY);
    B.rowGap = 5.0f;
    B.rowH   = std::clamp((listAvail - B.rowGap * 7.0f) / 8.0f, 36.0f, 52.0f);

    B.refreshBtn = Rectangle{ B.bx + B.bw - std::round(196.0f * sc), B.by + std::round(16.0f * sc),
                              std::round(172.0f * sc), std::round(32.0f * sc) };
    B.backBtn    = Rectangle{ B.bx + 22.0f, B.by + B.bh - std::round(44.0f * sc),
                              std::round(168.0f * sc), std::round(30.0f * sc) };
    B.joinBigBtn = Rectangle{ B.rightX + 12.0f, B.by + B.bh - std::round(92.0f * sc),
                              B.rightW - 24.0f, std::round(40.0f * sc) };
    return B;
}

} // namespace

MenuAction HudAndMenus::UpdateServerBrowser(const ControlInput& input, const NetSession& net, bool& outClickSfx) {
    outClickSfx = false;
    const auto& servers = net.GetDiscoveredServers();
    const int count = static_cast<int>(servers.size());
    if (count == 0) browserIdx_ = 0;
    else browserIdx_ = std::clamp(browserIdx_, 0, count - 1);

    if (input.menuBack) { outClickSfx = true; return MenuAction::ReturnToMenu; }
    if (IsKeyPressed(KEY_F5)) { outClickSfx = true; return MenuAction::MpBrowserRefresh; }
    if (count > 0) {
        if (input.menuUp)      { browserIdx_ = (browserIdx_ - 1 + count) % count; outClickSfx = true; }
        if (input.menuDown)    { browserIdx_ = (browserIdx_ + 1) % count; outClickSfx = true; }
        if (input.menuConfirm) { outClickSfx = true; return MenuAction::MpBrowserJoin; }
    }

    const BrowserLayout B = ComputeBrowserLayout();
    const Vector2 mp = GetMousePosition();
    const bool click = IsMouseButtonPressed(MOUSE_BUTTON_LEFT);

    if (click && CheckCollisionPointRec(mp, B.refreshBtn)) { outClickSfx = true; return MenuAction::MpBrowserRefresh; }
    if (click && CheckCollisionPointRec(mp, B.backBtn))    { outClickSfx = true; return MenuAction::ReturnToMenu; }
    if (count > 0 && click && CheckCollisionPointRec(mp, B.joinBigBtn)) { outClickSfx = true; return MenuAction::MpBrowserJoin; }

    const int maxRows = std::min(count, 8);
    for (int i = 0; i < maxRows; ++i) {
        float ry = B.listY + static_cast<float>(i) * (B.rowH + B.rowGap);
        Rectangle rowRect{ B.bx + 22.0f, ry, B.leftW - 22.0f, B.rowH };
        Rectangle inlineJoin{ rowRect.x + rowRect.width - std::round(100.0f * B.m.scale), ry + 6.0f,
                              std::round(92.0f * B.m.scale), B.rowH - 12.0f };
        if (CheckCollisionPointRec(mp, rowRect)) {
            if (GetMouseDelta().x != 0.0f || GetMouseDelta().y != 0.0f) browserIdx_ = i;
            if (click) {
                browserIdx_ = i;
                outClickSfx = true;
                if (CheckCollisionPointRec(mp, inlineJoin)) return MenuAction::MpBrowserJoin;
            }
        }
    }
    return MenuAction::None;
}

void HudAndMenus::DrawServerBrowser(const NetSession& net) const {
    const BrowserLayout B = ComputeBrowserLayout();
    const float sc = B.m.scale;
    const float fade = overlayFade_;
    const Vector2 mouse = GetMousePosition();
    const auto& servers = net.GetDiscoveredServers();
    const int count = static_cast<int>(servers.size());

    DrawRectangle(0, 0, static_cast<int>(B.m.sw), static_cast<int>(B.m.sh), WithAlpha(kUi.bgBackdrop, fade));
    DrawGlassCard({ B.bx, B.by, B.bw, B.bh }, 0.04f, kUi.bgDeep,
                  Color{ kUi.info.r, kUi.info.g, kUi.info.b, 195 }, kUi.info, true, fade, true);

    DrawTextFitted("NAVIGATEUR DE SERVEURS", static_cast<int>(B.bx + 24.0f), static_cast<int>(B.by + std::round(16.0f * sc)),
                   static_cast<int>(B.bw - 240.0f), std::clamp(static_cast<int>(std::round(24.0f * sc)), 18, 30),
                   14, kUi.info, true, 2, fade);

    bool refHov = CheckCollisionPointRec(mouse, B.refreshBtn);
    DrawPillBadge(B.refreshBtn, "RAFRAICHIR (F5)", std::clamp(static_cast<int>(std::round(13.0f * sc)), 11, 16),
                  refHov ? kUi.info : Color{ 22, 74, 122, 232 }, kUi.info, refHov ? kUi.bgDeep : WHITE, fade);

    // Status bar
    float stY = B.by + std::round(56.0f * sc);
    float stH = std::round(32.0f * sc);
    const int dots = static_cast<int>(std::fmod(GetTime() * 3.0, 4.0));
    const char* dotStr = (dots == 0) ? "" : (dots == 1) ? "." : (dots == 2) ? ".." : "...";
    const char* scopeStr = net.IsEosLoggedIn()
        ? "En ligne (EOS) + LAN"
        : (net.GetState() == NetConnState::Initializing ? "Connexion EOS... + LAN" : "LAN uniquement (EOS hors ligne)");
    char statusBuf[160];
    Color stCol = kUi.textSecondary;
    if (net.IsBrowserSearching()) {
        stCol = kUi.info;
        std::snprintf(statusBuf, sizeof(statusBuf), "Recherche en cours (%s)%s  (%d trouve%s)", scopeStr, dotStr, count, count > 1 ? "s" : "");
    } else if (count == 0) {
        stCol = kUi.warning;
        std::snprintf(statusBuf, sizeof(statusBuf), "Aucune partie trouvee (%s) - rafraichissement auto toutes les %.0f s", scopeStr, kNet.browserRefreshSec);
    } else {
        stCol = kUi.success;
        std::snprintf(statusBuf, sizeof(statusBuf), "%d partie%s active%s (%s) - cliquez sur [REJOINDRE] ou Entree", count, count > 1 ? "s" : "", count > 1 ? "s" : "", scopeStr);
    }
    DrawGlassCard({ B.bx + 22.0f, stY, B.bw - 44.0f, stH }, 0.24f, kUi.bgSubCard,
                  Color{ stCol.r, stCol.g, stCol.b, 120 }, stCol, false, fade, false);
    DrawCircle(static_cast<int>(B.bx + 38.0f), static_cast<int>(stY + stH * 0.5f), 5.0f, WithAlpha(stCol, fade));
    DrawTextFitted(statusBuf, static_cast<int>(B.bx + 52.0f), static_cast<int>(stY + (stH - 14.0f) * 0.5f),
                   static_cast<int>(B.bw - 84.0f), std::clamp(static_cast<int>(std::round(13.5f * sc)), 11, 16), 9, stCol, false, 0, fade);

    // Table headers
    float hdrY = B.by + std::round(102.0f * sc);
    int hf = std::clamp(static_cast<int>(std::round(12.0f * sc)), 10, 14);
    UiDrawText("HOTE & STATUT",   static_cast<int>(B.bx + 32.0f),               static_cast<int>(hdrY), hf, WithAlpha(kUi.textMuted, fade));
    UiDrawText("VILLE & REGLES",  static_cast<int>(B.bx + B.leftW * 0.31f),     static_cast<int>(hdrY), hf, WithAlpha(kUi.textMuted, fade));
    UiDrawText("JOUEURS",         static_cast<int>(B.bx + B.leftW - std::round(215.0f * sc)), static_cast<int>(hdrY), hf, WithAlpha(kUi.textMuted, fade));
    UiDrawText("PING",            static_cast<int>(B.bx + B.leftW - std::round(150.0f * sc)), static_cast<int>(hdrY), hf, WithAlpha(kUi.textMuted, fade));

    if (count == 0) {
        Rectangle emptyBox{ B.bx + 22.0f, B.listY, B.leftW - 22.0f, std::round(190.0f * sc) };
        DrawGlassCard(emptyBox, 0.08f, kUi.bgCard, kUi.borderSubtle, Color{ 0, 0, 0, 0 }, false, fade, false);
        const char* title = net.IsBrowserSearching() ? "RECHERCHE DE PARTIES EN COURS..." : "AUCUNE PARTIE TROUVEE";
        int ef = std::clamp(static_cast<int>(std::round(19.0f * sc)), 14, 24);
        int ew = UiMeasureText(title, ef);
        DrawCrispText(title, static_cast<int>(emptyBox.x + (emptyBox.width - static_cast<float>(ew)) * 0.5f),
                      static_cast<int>(emptyBox.y + std::round(52.0f * sc)), ef,
                      WithAlpha(net.IsBrowserSearching() ? kUi.info : kUi.warning, fade), WithAlpha(BLACK, fade), 1);
        const char* hint1 = "Creez une partie en ligne (EOS) ou LAN : elle apparaitra automatiquement ici.";
        int h1f = FitFontSize(hint1, static_cast<int>(emptyBox.width - 32.0f), std::clamp(static_cast<int>(std::round(13.5f * sc)), 11, 16), 10);
        UiDrawText(hint1, static_cast<int>(emptyBox.x + (emptyBox.width - static_cast<float>(UiMeasureText(hint1, h1f))) * 0.5f),
                 static_cast<int>(emptyBox.y + std::round(96.0f * sc)), h1f, WithAlpha(kUi.textSecondary, fade));
    } else {
        const int maxRows = std::min(count, 8);
        for (int i = 0; i < maxRows; ++i) {
            const NetServerEntry& srv = servers[i];
            bool sel = (i == browserIdx_);
            float ry = B.listY + static_cast<float>(i) * (B.rowH + B.rowGap);
            Rectangle rowRect{ B.bx + 22.0f, ry, B.leftW - 22.0f, B.rowH };
            DrawRectangleRounded(rowRect, 0.16f, 5, WithAlpha(sel ? Color{ 26, 52, 86, 238 } : kUi.bgRow, fade));
            DrawRectangleRoundedLinesEx(rowRect, 0.16f, 5, sel ? 1.5f : 1.0f, WithAlpha(sel ? kUi.info : kUi.borderSubtle, fade));

            const bool isEos = (srv.backend == NetBackend::EosP2P);
            DrawTextFitted(srv.hostName, static_cast<int>(rowRect.x + 12.0f), static_cast<int>(ry + 5.0f),
                           static_cast<int>(B.leftW * 0.27f), std::clamp(static_cast<int>(std::round(15.0f * sc)), 12, 18), 10, WHITE, true, 1, fade);

            DrawPillBadge({ rowRect.x + 12.0f, ry + B.rowH - 19.0f, std::round(64.0f * sc), 15.0f },
                          isEos ? "EN LIGNE" : "LAN", 9,
                          isEos ? Color{ 52, 232, 162, 46 } : Color{ 82, 226, 255, 42 },
                          isEos ? kUi.emerald : kUi.info, isEos ? kUi.emerald : kUi.info, fade);
            DrawPillBadge({ rowRect.x + 16.0f + std::round(64.0f * sc), ry + B.rowH - 19.0f, std::round(66.0f * sc), 15.0f },
                          srv.inRace ? "EN COMBAT" : "SALON", 9,
                          srv.inRace ? Color{ 255, 198, 46, 42 } : Color{ 72, 242, 142, 36 },
                          srv.inRace ? kUi.warning : kUi.success, srv.inRace ? kUi.warning : kUi.success, fade);

            const NetRaceConfig& rc = srv.raceConfig;
            char typeBuf[64], subType[64];
            std::snprintf(typeBuf, sizeof(typeBuf), "%s #%u", DmCityLabel(rc.dmCity), rc.dmCitySeed);
            DmFormatText(rc.dmFormat, rc.dmTimeLimitSec, rc.dmKillLimit, subType, sizeof(subType));
            float col2X = B.bx + B.leftW * 0.31f;
            int col2W = static_cast<int>((B.bx + B.leftW - std::round(220.0f * sc)) - col2X);
            DrawTextFitted(typeBuf, static_cast<int>(col2X), static_cast<int>(ry + 6.0f), std::max(60, col2W),
                           std::clamp(static_cast<int>(std::round(14.5f * sc)), 11, 17), 10, kUi.textPrimary, false, 0, fade);
            DrawTextFitted(subType, static_cast<int>(col2X), static_cast<int>(ry + B.rowH - 18.0f), std::max(60, col2W),
                           std::clamp(static_cast<int>(std::round(11.5f * sc)), 9, 14), 9, kUi.textMuted, false, 0, fade);

            char pBuf[16];
            std::snprintf(pBuf, sizeof(pBuf), "%d/%d", srv.playerCount, srv.maxPlayers);
            UiDrawText(pBuf, static_cast<int>(B.bx + B.leftW - std::round(210.0f * sc)),
                     static_cast<int>(ry + (B.rowH - 15.0f) * 0.5f), 15, WithAlpha(kUi.textPrimary, fade));

            if (isEos && srv.pingMs <= 0) {
                DrawCrispText("P2P", static_cast<int>(B.bx + B.leftW - std::round(150.0f * sc)),
                              static_cast<int>(ry + (B.rowH - 14.0f) * 0.5f), 14, WithAlpha(kUi.emerald, fade), WithAlpha(BLACK, fade), 1);
            } else {
                char pingBuf[20];
                std::snprintf(pingBuf, sizeof(pingBuf), "%d ms", srv.pingMs);
                DrawCrispText(pingBuf, static_cast<int>(B.bx + B.leftW - std::round(154.0f * sc)),
                              static_cast<int>(ry + (B.rowH - 14.0f) * 0.5f), 14, WithAlpha(PingColor(srv.pingMs), fade), WithAlpha(BLACK, fade), 1);
            }

            Rectangle inlineJoin{ rowRect.x + rowRect.width - std::round(100.0f * sc), ry + 6.0f,
                                  std::round(92.0f * sc), B.rowH - 12.0f };
            bool jHov = CheckCollisionPointRec(mouse, inlineJoin);
            DrawPillBadge(inlineJoin, "REJOINDRE", std::clamp(static_cast<int>(std::round(11.5f * sc)), 10, 14),
                          jHov ? kUi.emerald : Color{ 24, 134, 96, 232 }, kUi.emerald, jHov ? kUi.bgDeep : WHITE, fade);
        }
    }

    // Right preview panel
    Rectangle sideCard{ B.rightX, B.by + std::round(100.0f * sc), B.rightW, B.bh - std::round(148.0f * sc) };
    DrawGlassCard(sideCard, 0.05f, kUi.bgCard, kUi.borderSubtle, kUi.emerald, true, fade, false);

    if (count > 0) {
        const int idx = std::clamp(browserIdx_, 0, count - 1);
        const NetServerEntry& srv = servers[idx];
        const NetRaceConfig& rc   = srv.raceConfig;
        const bool isEos          = (srv.backend == NetBackend::EosP2P);

        DrawTextFitted("APERCU DE LA VILLE", static_cast<int>(B.rightX + 14.0f), static_cast<int>(sideCard.y + std::round(10.0f * sc)),
                       static_cast<int>(B.rightW - 28.0f), std::clamp(static_cast<int>(std::round(15.0f * sc)), 12, 18),
                       10, kUi.info, true, 1, fade);
        float mapH = std::clamp(sideCard.height * 0.38f, 118.0f, 178.0f);
        Rectangle mapBox{ B.rightX + 12.0f, sideCard.y + std::round(34.0f * sc), B.rightW - 24.0f, mapH };
        DrawCityPlan(mapBox, rc.dmCity, rc.dmCitySeed);

        float ty = mapBox.y + mapBox.height + std::round(12.0f * sc);
        float step = std::round(21.0f * sc);
        int sf = std::clamp(static_cast<int>(std::round(13.5f * sc)), 11, 16);
        int maxW = static_cast<int>(B.rightW - 26.0f);
        char line[96];

        if (isEos) std::snprintf(line, sizeof(line), "Hote : %s (En ligne EOS)", srv.hostName);
        else       std::snprintf(line, sizeof(line), "Hote : %s (%s:%u)", srv.hostName, srv.address.c_str(), static_cast<unsigned>(srv.port));
        DrawTextFitted(line, static_cast<int>(B.rightX + 14.0f), static_cast<int>(ty), maxW, sf, 9, WHITE, false, 0, fade); ty += step;

        std::snprintf(line, sizeof(line), "%s #%u  -  %s", DmCityLabel(rc.dmCity), rc.dmCitySeed, DmAmbianceLabel(rc.dmAmbiance));
        DrawTextFitted(line, static_cast<int>(B.rightX + 14.0f), static_cast<int>(ty), maxW, sf, 9, kUi.info, false, 0, fade); ty += step;

        char fmt[48];
        DmFormatText(rc.dmFormat, rc.dmTimeLimitSec, rc.dmKillLimit, fmt, sizeof(fmt));
        std::snprintf(line, sizeof(line), "Regles : %s  -  %d vehicules", fmt, rc.dmBotCount);
        DrawTextFitted(line, static_cast<int>(B.rightX + 14.0f), static_cast<int>(ty), maxW, sf, 9, kUi.textSecondary, false, 0, fade); ty += step;

        std::snprintf(line, sizeof(line), "Vehicule de l'hote : %s", DmArchetypeLabel(srv.hostVehicle));
        DrawTextFitted(line, static_cast<int>(B.rightX + 14.0f), static_cast<int>(ty), maxW, sf, 9, kUi.textSecondary, false, 0, fade); ty += step;

        if (isEos && srv.pingMs <= 0) {
            std::snprintf(line, sizeof(line), "Reseau : EOS P2P");
            DrawTextFitted(line, static_cast<int>(B.rightX + 14.0f), static_cast<int>(ty), maxW, sf, 9, kUi.emerald, false, 0, fade);
        } else {
            std::snprintf(line, sizeof(line), "Ping : %d ms", srv.pingMs);
            DrawTextFitted(line, static_cast<int>(B.rightX + 14.0f), static_cast<int>(ty), maxW, sf, 9, PingColor(srv.pingMs), false, 0, fade);
        }

        bool bigHov = CheckCollisionPointRec(mouse, B.joinBigBtn);
        DrawPillBadge(B.joinBigBtn, "REJOINDRE EN 1 CLIC", std::clamp(static_cast<int>(std::round(16.0f * sc)), 12, 20),
                      bigHov ? kUi.emerald : Color{ 26, 148, 106, 238 }, WHITE, bigHov ? kUi.bgDeep : WHITE, fade);
    } else {
        const char* ph = "Selectionnez un serveur";
        int pf = 15;
        UiDrawText(ph, static_cast<int>(B.rightX + (B.rightW - static_cast<float>(UiMeasureText(ph, pf))) * 0.5f),
                 static_cast<int>(sideCard.y + sideCard.height * 0.44f), pf, WithAlpha(kUi.textMuted, fade));
    }

    bool bHov = CheckCollisionPointRec(mouse, B.backBtn);
    DrawPillBadge(B.backBtn, "<< RETOUR (ECHAP)", std::clamp(static_cast<int>(std::round(12.5f * sc)), 10, 15),
                  bHov ? Color{ 68, 92, 134, 240 } : kUi.bgSubCard, kUi.borderBright, WHITE, fade);
    DrawTextFitted("Haut/Bas : Selectionner  |  Entree ou clic [REJOINDRE] : Connexion 1 clic  |  F5 : Rafraichir",
                   static_cast<int>(B.backBtn.x + B.backBtn.width + 16.0f),
                   static_cast<int>(B.backBtn.y + (B.backBtn.height - 13.0f) * 0.5f),
                   static_cast<int>(B.bx + B.bw - (B.backBtn.x + B.backBtn.width + 32.0f)),
                   std::clamp(static_cast<int>(std::round(12.5f * sc)), 10, 15), 9, kUi.textMuted, false, 0, fade);
}

// ============================================================================
// 8-Player Multiplayer Lobby (Zero overlap even with 8/8 players + Quick Chat)
// ============================================================================

namespace {

struct LobbyLayout {
    UiMetrics m;
    float bx, by, bw, bh;
    float leftW, rx, rw;
    float contentY;
    float rowStep, rowH;
    float mapCardH;
    float listY, listH;
};

LobbyLayout ComputeLobbyLayout() {
    LobbyLayout L{};
    L.m = ComputeUiMetrics();
    const float sc = L.m.scale;
    L.bw = std::min(std::round(1040.0f * sc), L.m.sw - 36.0f);
    L.bh = std::min(std::round(636.0f * sc),  L.m.sh - 36.0f);
    L.bx = (L.m.sw - L.bw) * 0.5f;
    L.by = (L.m.sh - L.bh) * 0.5f;
    L.leftW = std::round(L.bw * 0.54f);
    L.rx    = L.bx + L.leftW + 12.0f;
    L.rw    = L.bw - L.leftW - 34.0f;
    L.contentY = L.by + std::round(84.0f * sc);

    const float footerH = std::round(28.0f * sc);
    const float avail   = std::max(280.0f, (L.by + L.bh - footerH - 8.0f) - L.contentY);
    L.rowStep = avail / static_cast<float>(LobRowCount);
    L.rowH    = std::max(24.0f, L.rowStep - 5.0f);

    L.mapCardH = std::clamp(avail * 0.255f, 112.0f, 146.0f);
    L.listY    = L.contentY + L.mapCardH + 8.0f;
    L.listH    = std::max(180.0f, (L.by + L.bh - footerH - 8.0f) - L.listY);
    return L;
}

Rectangle LobbyRowRect(const LobbyLayout& L, int row) {
    return Rectangle{ L.bx + 22.0f, L.contentY + static_cast<float>(row) * L.rowStep, L.leftW - 28.0f, L.rowH };
}

Rectangle LobbyArrowRect(const LobbyLayout& L, int row, bool rightSide) {
    Rectangle rr = LobbyRowRect(L, row);
    float h = std::clamp(rr.height - 6.0f, 15.0f, 22.0f);
    float w = std::round(22.0f * L.m.scale);
    float y = rr.y + (rr.height - h) * 0.5f;
    float xr = rr.x + rr.width - w - 6.0f;
    float xl = xr - w - 4.0f;
    return Rectangle{ rightSide ? xr : xl, y, w, h };
}

} // namespace

MenuAction HudAndMenus::UpdateLobbyMenu(const ControlInput& input, Settings& s,
                                        NetSession& net, bool& outClickSfx) {
    outClickSfx = false;
    if (VoiceAsked(s, net)) return UpdateVoiceAsk(input, s, outClickSfx);
    if (voicePanel_) return UpdateVoicePanel(input, s, &net, outClickSfx);
    const bool isHost = net.IsHost();

    if (input.menuBack) { outClickSfx = true; return MenuAction::MpLeaveLobby; }
    if (input.menuUp)   { lobbyIdx_ = (lobbyIdx_ - 1 + LobRowCount) % LobRowCount; outClickSfx = true; }
    if (input.menuDown) { lobbyIdx_ = (lobbyIdx_ + 1) % LobRowCount; outClickSfx = true; }

    int delta = 0;
    if (input.menuLeft)  delta = -1;
    if (input.menuRight) delta =  1;
    bool confirm = input.menuConfirm;

    const LobbyLayout L = ComputeLobbyLayout();
    const Vector2 mp = GetMousePosition();
    const bool click = IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
    const bool moved = (GetMouseDelta().x != 0.0f || GetMouseDelta().y != 0.0f);

    for (int i = 0; i < LobRowCount; ++i) {
        Rectangle r = LobbyRowRect(L, i);
        if (!CheckCollisionPointRec(mp, r)) continue;
        if (moved) lobbyIdx_ = i;
        if (click) {
            lobbyIdx_ = i;
            outClickSfx = true;
            const bool isValue = (i == LobRowMyVehicle) || (isHost && i >= LobRowFormat && i <= LobRowDifficulty);
            if (isValue && CheckCollisionPointRec(mp, LobbyArrowRect(L, i, false))) {
                delta = -1;
            } else if (isValue && CheckCollisionPointRec(mp, LobbyArrowRect(L, i, true))) {
                delta = +1;
            } else {
                confirm = true;
            }
        }
        break;
    }

    if (confirm) {
        outClickSfx = true;
        if (lobbyIdx_ == LobRowStartOrReady) return isHost ? MenuAction::MpStartRace : MenuAction::MpToggleReady;
        if (lobbyIdx_ == LobRowLeave)        return MenuAction::MpLeaveLobby;
        if (lobbyIdx_ == LobRowVoice)        { OpenVoicePanel(); return MenuAction::None; }
        if (delta == 0) delta = 1;
    }

    if (delta != 0) {
        outClickSfx = true;
        if (lobbyIdx_ == LobRowMyVehicle) {
            s.dmVehicleArchetype = static_cast<DmArchetype>((static_cast<int>(s.dmVehicleArchetype) + delta + kDmArchetypeCount) % kDmArchetypeCount);
            return MenuAction::MpLocalVehicleChanged;
        }
        if (!isHost) return MenuAction::None;
        switch (lobbyIdx_) {
            case LobRowFormat:
                s.dmFormat = static_cast<DmWinFormat>((static_cast<int>(s.dmFormat) + delta + kDmWinFormatCount) % kDmWinFormatCount);
                break;
            case LobRowCity:
                CycleCity(s, delta);
                break;

            case LobRowAmbiance:
                s.dmAmbiance = static_cast<DmAmbiance>((static_cast<int>(s.dmAmbiance) + delta + kDmAmbianceCount) % kDmAmbianceCount);
                break;
            case LobRowTime:    s.dmTimeLimitSec = CyclePreset(s.dmTimeLimitSec, kDmTimePresets, 3, delta); break;
            case LobRowKills:   s.dmKillLimit    = CyclePreset(s.dmKillLimit, kDmKillPresets, 3, delta);    break;
            case LobRowFuncDmg: s.dmFunctionalDamage = !s.dmFunctionalDamage;                               break;
            case LobRowBots:    s.dmBotCount     = CyclePreset(s.dmBotCount, kDmBotPresets, 4, delta);      break;
            case LobRowDifficulty:
                s.difficulty = static_cast<AIDifficulty>((static_cast<int>(s.difficulty) + delta + 3) % 3);
                break;
            default: return MenuAction::None;
        }
        return MenuAction::MpHostSettingsChanged;
    }
    return MenuAction::None;
}

void HudAndMenus::DrawLobbyMenu(const Settings& s, const NetSession& net) const {
    const LobbyLayout L = ComputeLobbyLayout();
    const float sc = L.m.scale;
    const float fade = overlayFade_;
    const Vector2 mouse = GetMousePosition();

    DrawRectangle(0, 0, static_cast<int>(L.m.sw), static_cast<int>(L.m.sh), WithAlpha(kUi.bgBackdrop, fade));
    DrawGlassCard({ L.bx, L.by, L.bw, L.bh }, 0.04f, kUi.bgDeep,
                  Color{ kUi.emerald.r, kUi.emerald.g, kUi.emerald.b, 195 },
                  kUi.emerald, true, fade, true);

    const bool isHost = net.IsHost();
    const NetRaceConfig& cfg = net.GetRaceConfig();
    const Color modeAc = kDmPink;

    // Header + Role & Network visibility pills
    const bool isEosLobby = (net.GetBackend() == NetBackend::EosP2P);
    char title[96];
    std::snprintf(title, sizeof(title), "SALON %s", isEosLobby ? "EN LIGNE" : "LAN DIRECT");
    int tf = std::clamp(static_cast<int>(std::round(24.0f * sc)), 18, 30);
    DrawCrispText(title, static_cast<int>(L.bx + 22.0f), static_cast<int>(L.by + std::round(15.0f * sc)),
                  tf, WithAlpha(kUi.emerald, fade), WithAlpha(BLACK, fade), 2);
    int tw = UiMeasureText(title, tf);
    DrawPillBadge({ L.bx + 32.0f + static_cast<float>(tw), L.by + std::round(18.0f * sc),
                    std::round(70.0f * sc), std::round(22.0f * sc) },
                  isHost ? "HOTE" : "CLIENT", 11,
                  isHost ? Color{ 255, 208, 48, 46 } : Color{ 82, 226, 255, 42 },
                  isHost ? kUi.gold : kUi.info, isHost ? kUi.gold : kUi.info, fade);

    char visBanner[64];
    if (isEosLobby) std::snprintf(visBanner, sizeof(visBanner), "PUBLIC - VISIBLE DANS LE NAVIGATEUR");
    else            std::snprintf(visBanner, sizeof(visBanner), "LAN DIRECT - %s", net.GetRoomCode().c_str());
    int vf = std::clamp(static_cast<int>(std::round(12.5f * sc)), 10, 15);
    int vw = UiMeasureText(visBanner, vf) + 26;
    DrawPillBadge({ L.bx + L.bw - static_cast<float>(vw) - 22.0f, L.by + std::round(16.0f * sc),
                    static_cast<float>(vw), std::round(26.0f * sc) },
                  visBanner, vf, isEosLobby ? Color{ 20, 62, 46, 232 } : Color{ 20, 46, 72, 232 },
                  isEosLobby ? kUi.emerald : kUi.info, isEosLobby ? kUi.emerald : kUi.info, fade);

    DrawTextFitted(net.GetStatusMessage().c_str(), static_cast<int>(L.bx + 24.0f),
                   static_cast<int>(L.by + std::round(50.0f * sc)), static_cast<int>(L.bw - 48.0f),
                   std::clamp(static_cast<int>(std::round(13.0f * sc)), 10, 16), 9, kUi.textSecondary, false, 0, fade);

    // Left Column: Aligned Lobby Settings
    const auto& players = net.GetPlayers();
    bool localReady = (net.GetLocalSlot() >= 0 && net.GetLocalSlot() < static_cast<int>(players.size()))
        ? players[net.GetLocalSlot()].ready : false;

    static const char* labels[LobRowCount] = {
        "", "Ma voiture", "Voix entre les joueurs", "Format", "Ville", "Ambiance", "Duree", "Limite de kills",
        "Degats fonctionnels", "Combattants (IA incluses)", "Niveau des IA", ""
    };
    static const char* kDiff[3] = { "FACILE", "NORMALE", "DIFFICILE" };
    const int rowF = std::clamp(static_cast<int>(L.rowH * 0.52f), 11, 16);

    for (int i = 0; i < LobRowCount; ++i) {
        Rectangle r = LobbyRowRect(L, i);
        bool sel = (i == lobbyIdx_);
        bool hov = CheckCollisionPointRec(mouse, r);
        float cy = r.y + r.height * 0.5f;

        if (i == LobRowStartOrReady || i == LobRowLeave) {
            char actTxt[80];
            if (i == LobRowStartOrReady) {
                if (isHost) std::snprintf(actTxt, sizeof(actTxt), "LANCER LE COMBAT  (%d JOUEURS)", net.GetConnectedCount());
                else        std::snprintf(actTxt, sizeof(actTxt), localReady ? "STATUT : PRET  (Entree = Annuler)" : "ME DECLARER PRET");
            } else {
                std::snprintf(actTxt, sizeof(actTxt), "<<  QUITTER LE SALON");
            }
            Color ac = (i == LobRowStartOrReady) ? (isHost ? kUi.crimson : (localReady ? kUi.success : kUi.emerald)) : kUi.danger;
            Color bg = sel ? Color{ ac.r, ac.g, ac.b, static_cast<unsigned char>(i == LobRowStartOrReady ? 220 : 72) }
                     : (hov ? kUi.bgRowHover : Color{ ac.r, ac.g, ac.b, static_cast<unsigned char>(i == LobRowStartOrReady ? 92 : 28) });
            DrawRectangleRounded(r, 0.22f, 5, WithAlpha(bg, fade));
            DrawRectangleRoundedLinesEx(r, 0.22f, 5, sel ? 1.5f : 1.0f, WithAlpha(sel ? WHITE : ac, fade));
            int f = FitFontSize(actTxt, static_cast<int>(r.width - 20.0f), rowF, 10);
            int wTxt = UiMeasureText(actTxt, f);
            DrawCrispText(actTxt, static_cast<int>(r.x + (r.width - static_cast<float>(wTxt)) * 0.5f),
                          static_cast<int>(cy - static_cast<float>(f) * 0.5f), f,
                          WithAlpha(WHITE, fade), WithAlpha(BLACK, fade), 1);
            continue;
        }

        const bool editable = i == LobRowMyVehicle || (isHost && i != LobRowVoice);

        Color bg = sel ? Color{ modeAc.r, modeAc.g, modeAc.b, 54 }
                 : (hov ? kUi.bgRowHover : kUi.bgRow);
        DrawRectangleRounded(r, 0.22f, 5, WithAlpha(bg, fade));
        if (sel) {
            DrawRectangleRoundedLinesEx(r, 0.22f, 5, 1.3f, WithAlpha(modeAc, fade));
            DrawRectangleRounded({ r.x, r.y + 2.0f, 3.5f, r.height - 4.0f }, 0.5f, 4, WithAlpha(modeAc, fade));
        }

        DrawTextFitted(labels[i], static_cast<int>(r.x + 12.0f), static_cast<int>(cy - static_cast<float>(rowF) * 0.5f),
                       static_cast<int>(r.width * 0.38f), rowF, 10,
                       editable || i == LobRowVoice ? (sel ? WHITE : kUi.textSecondary) : kUi.textMuted, sel, 1, fade);

        char valBuf[72];
        switch (i) {
            case LobRowMyVehicle: std::snprintf(valBuf, sizeof(valBuf), "%s, %s", DmArchetypeLabel(s.dmVehicleArchetype), CarBodyName(s.dmVehicleArchetype, s.Car().body)); break;
            case LobRowFormat:    std::snprintf(valBuf, sizeof(valBuf), "%s", DmWinFormatLabel(cfg.dmFormat)); break;
            case LobRowVoice:     std::snprintf(valBuf, sizeof(valBuf), "%s", isEosLobby ? VoiceModeLabel(s.voiceMode) : "EN LIGNE SEULEMENT"); break;
            case LobRowCity:      std::snprintf(valBuf, sizeof(valBuf), "%s", DmCityLabel(cfg.dmCity)); break;
            case LobRowAmbiance:  std::snprintf(valBuf, sizeof(valBuf), "%s", DmAmbianceLabel(cfg.dmAmbiance)); break;
            case LobRowTime:
                if (cfg.dmFormat == DmWinFormat::KillsOnly) std::snprintf(valBuf, sizeof(valBuf), "SANS LIMITE");
                else                                        std::snprintf(valBuf, sizeof(valBuf), "%d MIN", cfg.dmTimeLimitSec / 60);
                break;
            case LobRowKills:
                if (cfg.dmFormat == DmWinFormat::TimeOnly) std::snprintf(valBuf, sizeof(valBuf), "SANS LIMITE");
                else                                       std::snprintf(valBuf, sizeof(valBuf), "%d KILLS", cfg.dmKillLimit);
                break;
            case LobRowFuncDmg:    std::snprintf(valBuf, sizeof(valBuf), "%s", cfg.dmFunctionalDamage ? "ACTIFS" : "VISUELS SEULS"); break;
            case LobRowBots:       std::snprintf(valBuf, sizeof(valBuf), "%d VEHICULES", cfg.dmBotCount); break;
            case LobRowDifficulty: std::snprintf(valBuf, sizeof(valBuf), "%s", kDiff[std::clamp(static_cast<int>(cfg.difficulty), 0, 2)]); break;
            default:               valBuf[0] = '\0'; break;
        }

        if (editable) {
            Rectangle al = LobbyArrowRect(L, i, false);
            Rectangle ar = LobbyArrowRect(L, i, true);
            DrawArrowPair(al, ar, sel, mouse, modeAc, fade);
            int maxW = static_cast<int>(al.x - (r.x + r.width * 0.39f) - 8.0f);
            DrawTextRightFitted(valBuf, static_cast<int>(al.x - 8.0f), static_cast<int>(cy - static_cast<float>(rowF) * 0.5f),
                                std::max(40, maxW), rowF, 10, sel ? WHITE : kUi.textPrimary, sel, 1, fade);
        } else {
            DrawTextRightFitted(valBuf, static_cast<int>(r.x + r.width - 10.0f), static_cast<int>(cy - static_cast<float>(rowF) * 0.5f),
                                static_cast<int>(r.width * 0.58f), rowF, 10, kUi.textMuted, false, 0, fade);
        }
    }

    // Right Column Top: city card
    DrawGlassCard({ L.rx, L.contentY, L.rw, L.mapCardH }, 0.08f, kUi.bgCard,
                  Color{ modeAc.r, modeAc.g, modeAc.b, 175 }, modeAc, true, fade, false);

    char mapTitle[72];
    std::snprintf(mapTitle, sizeof(mapTitle), "%s #%u", DmCityLabel(cfg.dmCity), cfg.dmCitySeed);

    float ms = std::clamp(L.mapCardH - 22.0f, 76.0f, 114.0f);
    float mBoxX = L.rx + L.rw - ms - 12.0f;
    float mBoxY = L.contentY + (L.mapCardH - ms) * 0.5f;
    int infoMaxW = static_cast<int>(mBoxX - (L.rx + 12.0f) - 8.0f);
    DrawTextFitted(mapTitle, static_cast<int>(L.rx + 12.0f), static_cast<int>(L.contentY + 9.0f), infoMaxW,
                   std::clamp(static_cast<int>(std::round(15.0f * sc)), 12, 18), 10, kUi.gold, true, 1, fade);

    char infoLine[72];
    DmFormatText(cfg.dmFormat, cfg.dmTimeLimitSec, cfg.dmKillLimit, infoLine, sizeof(infoLine));
    DrawTextFitted(infoLine, static_cast<int>(L.rx + 12.0f), static_cast<int>(L.contentY + 32.0f), infoMaxW, 13, 10, WHITE, false, 0, fade);

    std::snprintf(infoLine, sizeof(infoLine), "%s", DmAmbianceLabel(cfg.dmAmbiance));
    DrawTextFitted(infoLine, static_cast<int>(L.rx + 12.0f), static_cast<int>(L.contentY + 72.0f), infoMaxW, 12, 9, kUi.success, false, 0, fade);

    DrawCityPlan({ mBoxX - 3.0f, mBoxY - 3.0f, ms + 6.0f, ms + 6.0f }, cfg.dmCity, cfg.dmCitySeed);

    // Right Column Bottom: 8-Player Roster + Quick Chat (mathematically sized for 8/8 players + chat with 0 overlap!)
    DrawGlassCard({ L.rx, L.listY, L.rw, L.listH }, 0.06f, kUi.bgCard, kUi.borderSubtle, kUi.emerald, true, fade, false);
    char rosterTitle[48];
    std::snprintf(rosterTitle, sizeof(rosterTitle), "PILOTES CONNECTES  (%d / %d)", net.GetConnectedCount(), kNet.maxHumanPlayers);
    DrawTextFitted(rosterTitle, static_cast<int>(L.rx + 12.0f), static_cast<int>(L.listY + 8.0f),
                   static_cast<int>(L.rw - 24.0f), std::clamp(static_cast<int>(std::round(14.5f * sc)), 12, 18),
                   10, kUi.gold, true, 1, fade);

    const auto& chatMsgs = net.GetChatMessages();
    const int chatShown = std::min<int>(static_cast<int>(chatMsgs.size()), 3);
    const float chatZoneH = (chatShown > 0) ? (static_cast<float>(chatShown) * 21.0f + 10.0f) : 6.0f;
    const float rosterTop = L.listY + std::round(30.0f * sc);
    const float rosterAvail = std::max(140.0f, (L.listY + L.listH - chatZoneH) - rosterTop);
    const float pStep = std::clamp(rosterAvail / static_cast<float>(kNet.maxHumanPlayers), 20.0f, 32.0f);
    const float pH    = std::max(17.0f, pStep - 3.0f);
    const int pf      = std::clamp(static_cast<int>(pH * 0.56f), 10, 14);

    float rowY = rosterTop;
    for (const auto& p : players) {
        if (!p.connected) continue;
        bool isMe = (p.slot == net.GetLocalSlot());
        Rectangle pr{ L.rx + 8.0f, rowY, L.rw - 16.0f, pH };
        DrawRectangleRounded(pr, 0.24f, 4, WithAlpha(isMe ? Color{ 24, 64, 92, 232 } : kUi.bgRow, fade));
        if (isMe) DrawRectangleRoundedLinesEx(pr, 0.24f, 4, 1.1f, WithAlpha(kUi.emerald, fade));

        if (net.Voice().Speaking(p.slot)) DrawCircleV({ pr.x + pr.width - std::round(76.0f * sc) - 13.0f, pr.y + pr.height * 0.5f }, 4.0f, WithAlpha(kUi.success, fade));

        char pLine[80];
        std::snprintf(pLine, sizeof(pLine), "%d. %s  [%s]", p.slot + 1, p.name[0] ? p.name : "PILOTE",
                      DmArchetypeLabel(p.vehicle));
        float badgeW = std::round(76.0f * sc);
        DrawTextFitted(pLine, static_cast<int>(pr.x + 8.0f), static_cast<int>(pr.y + (pr.height - static_cast<float>(pf)) * 0.5f),
                       static_cast<int>(pr.width - badgeW - 18.0f), pf, 9, isMe ? kUi.emerald : WHITE, false, 0, fade);

        const char* tag = p.isHost ? "HOTE" : (p.ready ? "PRET" : "ATTENTE");
        Color tagCol = p.isHost ? kUi.gold : (p.ready ? kUi.success : kUi.textMuted);
        char rInfo[32];
        if (!p.isHost && p.pingMs > 0) std::snprintf(rInfo, sizeof(rInfo), "%s %dms", tag, p.pingMs);
        else                           std::snprintf(rInfo, sizeof(rInfo), "%s", tag);
        DrawPillBadge({ pr.x + pr.width - badgeW - 4.0f, pr.y + 2.0f, badgeW, pr.height - 4.0f },
                      rInfo, std::max(9, pf - 2), Color{ tagCol.r, tagCol.g, tagCol.b, 36 }, tagCol, tagCol, fade);

        rowY += pStep;
    }

    // Quick Chat feed cleanly pinned at bottom of roster card (never overlaps the 8 player cards!)
    if (chatShown > 0) {
        float cy = L.listY + L.listH - 6.0f;
        int startCi = static_cast<int>(chatMsgs.size()) - 1;
        for (int k = 0; k < chatShown; ++k) {
            const auto& cm = chatMsgs[static_cast<size_t>(startCi - k)];
            float alpha = std::clamp(cm.timer / 0.7f, 0.0f, 1.0f) * fade;
            char cLine[96];
            std::snprintf(cLine, sizeof(cLine), "%s : %s", cm.senderName, NetSession::QuickChatText(cm.msgId));
            cy -= 20.0f;
            DrawRectangleRounded({ L.rx + 10.0f, cy, L.rw - 20.0f, 18.0f }, 0.28f, 4,
                                 Color{ 14, 34, 52, static_cast<unsigned char>(215.0f * alpha) });
            DrawTextFitted(cLine, static_cast<int>(L.rx + 16.0f), static_cast<int>(cy + 3.0f),
                           static_cast<int>(L.rw - 32.0f), 11, 9, kUi.emerald, false, 0, alpha);
        }
    }

    const char* lobHelp = "Fleches/Souris : Regler  |  [1] Bien joue! [2] Pardon! [3] Pret! [4] Revanche!  |  Echap : Quitter";
    DrawTextFitted(lobHelp, static_cast<int>(L.bx + 22.0f), static_cast<int>(L.by + L.bh - std::round(22.0f * sc)),
                   static_cast<int>(L.bw - 44.0f), std::clamp(static_cast<int>(std::round(12.0f * sc)), 10, 15),
                   9, kUi.textMuted, false, 0, fade);
    if (VoiceAsked(s, net)) DrawVoiceAsk(s);
    else if (voicePanel_)   DrawVoicePanel(s, &net);
}

} // namespace game
