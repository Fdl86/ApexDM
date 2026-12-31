// Voice between players: its own page (options, lobby, pause), the question asked once, and what shows that a microphone
// is open. Included at the end of hud.cpp so it shares the UI palette and drawing helpers.

namespace game {

namespace {

enum VoiceRow : int {
    VoiMode = 0,
    VoiKill,
    VoiVolume,
    VoiSensitivity,
    VoiFirstPlayer // One row for each other player of the lobby, then the way back
};

struct VoicePage {
    Rectangle area;
    int   count = 0;              // Rows, way back included
    int   slots[kVoiceSlots]{};   // Players
    int   players = 0;
    float step = 0.0f, infoY = 0.0f;
    int   Back() const { return count - 1; }
    Rectangle Row(int i) const { return { area.x, area.y + static_cast<float>(i) * step, area.width, step - 4.0f }; }
    Rectangle Slider(int i) const {
        const Rectangle r = Row(i);
        const float w = std::clamp(r.width * 0.34f, 118.0f, 210.0f);
        return { r.x + r.width - w - 12.0f, r.y + 2.0f, w, r.height - 4.0f };
    }
    Rectangle Arrow(int i, bool right) const {
        const Rectangle r = Row(i);
        const float h = std::clamp(r.height - 6.0f, 15.0f, 24.0f), w = 26.0f;
        const float xr = r.x + r.width - w - 6.0f;
        return { right ? xr : xr - w - 5.0f, r.y + (r.height - h) * 0.5f, w, h };
    }
};

VoicePage MakeVoicePage(Rectangle area, const NetSession* net) {
    VoicePage p;
    p.area = area;
    if (net && net->GetBackend() == NetBackend::EosP2P && net->IsOnlineActive())
        for (const auto& o : net->GetPlayers()) if (o.connected && o.slot != net->GetLocalSlot() && o.slot >= 0 && o.slot < kVoiceSlots && p.players < kVoiceSlots) p.slots[p.players++] = o.slot;
    p.count = VoiFirstPlayer + p.players + 1;
    const float infoH = std::clamp(area.height * 0.42f, 130.0f, 250.0f);
    p.step  = std::clamp((area.height - infoH) / static_cast<float>(p.count), 21.0f, 40.0f);
    p.infoY = area.y + p.step * static_cast<float>(p.count) + 6.0f;
    return p;
}

// Left column of the options below its tabs, or a card in the middle of the screen
Rectangle VoiceTabArea(const MainMenuLayout& L) {
    const float top = L.cardsY + OptTabRect(L, 0).height + std::round(14.0f * L.m.scale);
    return { L.rowX, top, L.rowW, L.leftPanelY + L.leftPanelH - 10.0f - top };
}

Rectangle VoiceCard(const UiMetrics& m, float wantW, float wantH) {
    const float w = std::min(std::round(wantW * m.scale), m.sw - 36.0f), h = std::min(std::round(wantH * m.scale), m.sh - 36.0f);
    return { std::round((m.sw - w) * 0.5f), std::round((m.sh - h) * 0.5f), w, h };
}

Rectangle VoiceCardArea(const UiMetrics& m) {
    const Rectangle c = VoiceCard(m, 640.0f, 620.0f);
    const float head = std::round(62.0f * m.scale);
    return { c.x + 20.0f, c.y + head, c.width - 40.0f, c.height - head - 14.0f };
}

const char* VoiceModeLabel(VoiceMode m) {
    return m == VoiceMode::Off ? "COUPEE" : m == VoiceMode::PushToTalk ? "TOUCHE POUR PARLER" : "MICRO OUVERT";
}

// Cut at the spaces. Returns the bottom of the text
float DrawWrapped(const std::string& text, float x, float y, float w, int font, Color c, float alpha) {
    const float lineH = static_cast<float>(SnapPixelFont(font)) + 4.0f;
    std::string line;
    size_t at = 0;
    while (at < text.size()) {
        size_t end = text.find(' ', at);
        if (end == std::string::npos) end = text.size();
        const std::string word = text.substr(at, end - at), longer = line.empty() ? word : line + " " + word;
        if (!line.empty() && static_cast<float>(UiMeasureText(longer.c_str(), font)) > w) {
            UiDrawText(line.c_str(), static_cast<int>(x), static_cast<int>(y), font, WithAlpha(c, alpha));
            y += lineH;
            line = word;
        } else line = longer;
        at = end + 1;
    }
    if (!line.empty()) { UiDrawText(line.c_str(), static_cast<int>(x), static_cast<int>(y), font, WithAlpha(c, alpha)); y += lineH; }
    return y;
}

void DrawMicIcon(float cx, float cy, float h, Color c, bool crossed) {
    const float w = h * 0.36f;
    DrawRectangleRounded({ cx - w * 0.5f, cy - h * 0.5f, w, h * 0.58f }, 1.0f, 6, c);
    DrawRing({ cx, cy - h * 0.10f }, h * 0.27f, h * 0.35f, 0.0f, 180.0f, 14, c);
    DrawRectangleRec({ cx - h * 0.04f, cy + h * 0.24f, h * 0.08f, h * 0.20f }, c);
    DrawRectangleRec({ cx - h * 0.18f, cy + h * 0.42f, h * 0.36f, h * 0.08f }, c);
    if (crossed) DrawLineEx({ cx - h * 0.42f, cy - h * 0.45f }, { cx + h * 0.42f, cy + h * 0.45f }, std::max(2.0f, h * 0.12f), Color{ 255, 70, 62, c.a });
}

const char* VoiceStateLabel(const NetSession& net) {
    switch (net.GetVoiceState()) {
        case NetSession::VoiceState::Joining:    return "Connexion au salon vocal...";
        case NetSession::VoiceState::On:         return "Salon vocal connecte.";
        case NetSession::VoiceState::NoMic:      return "Aucun micro utilisable : vous entendez les autres, ils ne vous entendent pas.";
        case NetSession::VoiceState::NotAllowed: return "Epic refuse la voix pour ce salon.";
        case NetSession::VoiceState::Failed:     return "Salon vocal indisponible pour l'instant.";
        default:                                 return "";
    }
}

constexpr int kVoiceAnswers = 3; // Key to talk, open microphone, no
Rectangle VoiceAnswerRect(Rectangle card, float sc, int i) {
    const float h = std::round(38.0f * sc), step = h + std::round(8.0f * sc);
    return { card.x + 24.0f, card.y + card.height - 18.0f - step * static_cast<float>(kVoiceAnswers - i) + step - h, card.width - 48.0f, h };
}

} // namespace

// ----------------------------------------------------------------------------
// The page
// ----------------------------------------------------------------------------

MenuAction HudAndMenus::UpdateVoicePage(Rectangle area, const ControlInput& input, Settings& s, NetSession* net, bool& outClickSfx, bool& leave) {
    const VoicePage P = MakeVoicePage(area, net);
    const Vector2 mouse = GetMousePosition();
    const bool moved = Vector2LengthSqr(GetMouseDelta()) > 0.25f, click = IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
    voiceIdx_ = std::clamp(voiceIdx_, 0, P.count - 1);

    auto setSlider = [&](int row) {
        const Rectangle sr = P.Slider(row);
        const int v = std::clamp(static_cast<int>(std::round((mouse.x - sr.x) / std::max(1.0f, sr.width) * 20.0f)) * 5, 0, 100);
        int& value = row == VoiVolume ? s.voiceVolume : s.voiceSensitivity;
        if (v == value) return MenuAction::None;
        value = v;
        return MenuAction::VoiceChanged;
    };
    if (voiceDrag_ >= 0) {
        if (IsMouseButtonDown(MOUSE_BUTTON_LEFT)) return setSlider(voiceDrag_);
        voiceDrag_ = -1;
    }

    if (input.menuUp)   { voiceIdx_ = (voiceIdx_ - 1 + P.count) % P.count; outClickSfx = true; }
    if (input.menuDown) { voiceIdx_ = (voiceIdx_ + 1) % P.count; outClickSfx = true; }
    int  delta = input.menuRight ? 1 : (input.menuLeft ? -1 : 0);
    bool confirm = input.menuConfirm;
    for (int i = 0; i < P.count; ++i) {
        if (!CheckCollisionPointRec(mouse, P.Row(i))) continue;
        if (moved) voiceIdx_ = i;
        if (!click) break;
        voiceIdx_ = i;
        outClickSfx = true;
        if (i == VoiVolume || i == VoiSensitivity) {
            if (!CheckCollisionPointRec(mouse, P.Slider(i))) return MenuAction::None;
            voiceDrag_ = i;
            return setSlider(i);
        }
        if (i == VoiMode && CheckCollisionPointRec(mouse, P.Arrow(i, false))) delta = -1;
        else confirm = true;
        break;
    }

    if (voiceIdx_ == P.Back()) {
        if (confirm) { leave = true; outClickSfx = true; }
        return MenuAction::None;
    }
    if (delta == 0 && confirm) delta = 1;
    if (delta == 0) return MenuAction::None;
    outClickSfx = true;
    switch (voiceIdx_) {
        case VoiMode:
            s.voiceMode = static_cast<VoiceMode>((static_cast<int>(s.voiceMode) + delta + 3) % 3);
            if (s.voiceMode != VoiceMode::Off) s.voiceConsent = 1; // Chosen here, under the text that says what it does
            return MenuAction::VoiceChanged;
        case VoiKill:        s.voiceOnKill = !s.voiceOnKill; return MenuAction::VoiceChanged;
        case VoiVolume:      s.voiceVolume      = std::clamp(s.voiceVolume + delta * 5, 0, 100);      return MenuAction::VoiceChanged;
        case VoiSensitivity: s.voiceSensitivity = std::clamp(s.voiceSensitivity + delta * 5, 0, 100); return MenuAction::VoiceChanged;
        default:
            if (net) net->Voice().ToggleMuted(P.slots[voiceIdx_ - VoiFirstPlayer]);
            return MenuAction::None;
    }
}

void HudAndMenus::DrawVoicePage(Rectangle area, const Settings& s, const NetSession* net) const {
    const VoicePage P = MakeVoicePage(area, net);
    const float sc = ComputeUiMetrics().scale, fade = overlayFade_;
    const Vector2 mouse = GetMousePosition();
    const int font = std::clamp(static_cast<int>(std::round(15.0f * sc)), 12, 19);
    const bool off = s.voiceMode == VoiceMode::Off;
    static const char* kLabels[VoiFirstPlayer] = { "Voix des joueurs", "Voix apres un kill", "Volume des voix", "Sensibilite du micro ouvert" };

    for (int i = 0; i < P.count; ++i) {
        const Rectangle r = P.Row(i);
        const bool sel = i == voiceIdx_, back = i == P.Back();
        const Color ac = back ? kUi.danger : kUi.emerald;
        DrawRectangleRounded(r, 0.22f, 5, WithAlpha(sel ? Color{ ac.r, ac.g, ac.b, 52 } : CheckCollisionPointRec(mouse, r) ? kUi.bgRowHover : kUi.bgRow, fade));
        if (sel) DrawRectangleRoundedLinesEx(r, 0.22f, 5, 1.3f, WithAlpha(ac, fade));
        const float ty = r.y + (r.height - static_cast<float>(SnapPixelFont(font))) * 0.5f;
        if (back) {
            DrawCenteredCrisp("<<  RETOUR", r.x + r.width * 0.5f, ty, font, sel ? WHITE : ac, fade, 1);
            continue;
        }
        const bool dim = off && i != VoiMode;
        std::string label = i < VoiFirstPlayer ? kLabels[i] : "";
        const int slot = i >= VoiFirstPlayer ? P.slots[i - VoiFirstPlayer] : -1;
        if (slot >= 0 && slot < static_cast<int>(net->GetPlayers().size())) label = std::string("Entendre ") + net->GetPlayers()[static_cast<size_t>(slot)].name;
        DrawTextFitted(label.c_str(), static_cast<int>(r.x + 12.0f), static_cast<int>(ty), static_cast<int>(r.width * 0.50f), font, 10,
                       dim ? kUi.textMuted : sel ? WHITE : kUi.textPrimary, sel, 1, fade);
        if (i == VoiMode) {
            const Rectangle al = P.Arrow(i, false);
            DrawArrowPair(al, P.Arrow(i, true), sel, mouse, ac, fade);
            DrawTextRightFitted(VoiceModeLabel(s.voiceMode), static_cast<int>(al.x - 8.0f), static_cast<int>(ty), static_cast<int>(r.width * 0.42f), font, 10,
                                off ? kUi.textSecondary : kUi.emerald, sel, 1, fade);
        } else if (i == VoiVolume || i == VoiSensitivity) {
            const int v = i == VoiVolume ? s.voiceVolume : s.voiceSensitivity;
            char txt[16];
            std::snprintf(txt, sizeof(txt), "%d%%", v);
            const Rectangle sr = P.Slider(i);
            DrawSliderControl(sr, static_cast<float>(v) / 100.0f, dim ? kUi.textMuted : ac, sel || voiceDrag_ == i, CheckCollisionPointRec(mouse, sr), txt, sc, fade);
        } else {
            const float h = std::clamp(r.height - 8.0f, 14.0f, 22.0f), w = std::round(h * 2.25f);
            const bool on = i == VoiKill ? s.voiceOnKill : !net->Voice().Muted(slot);
            DrawToggleSwitch({ r.x + r.width - w - 10.0f, r.y + (r.height - h) * 0.5f, w, h }, on && !dim, ac, CheckCollisionPointRec(mouse, r), fade);
        }
    }

    // What the choices really do
    const bool pad = IsGamepadAvailable(0);
    const std::string talk = ActionLabel(s, GameAction::Talk, pad), cut = ActionLabel(s, GameAction::CutMic, false);
    std::string how = off ? "Voix coupee : votre micro n'est jamais ouvert et vous n'entendez personne."
                    : s.voiceMode == VoiceMode::PushToTalk ? "Votre micro s'ouvre quand vous tenez " + talk + "."
                                                           : "Votre micro reste ouvert dans les salons et les combats en ligne.";
    if (!off) how += s.voiceOnKill ? " Apres un kill entre deux joueurs qui l'acceptent, leurs deux micros s'ouvrent aussi 2,5 s, sans touche et sans distance." : " Il ne s'ouvre pas apres un kill.";
    const int f = std::clamp(static_cast<int>(std::round(13.0f * sc)), 11, 17);
    float y = P.infoY + 4.0f;
    const float x = area.x + 6.0f, w = area.width - 12.0f, gap = 5.0f * sc, bottom = area.y + area.height;
    if (net && !off && net->GetVoiceState() != NetSession::VoiceState::None) y = DrawWrapped(VoiceStateLabel(*net), x, y, w, f, kUi.gold, fade) + gap;
    y = DrawWrapped(how, x, y, w, f, WHITE, fade) + gap;
    if (y < bottom - 30.0f) y = DrawWrapped("Un voyant rouge s'affiche tant que votre micro est ouvert. " + cut + " le coupe a tout moment.", x, y, w, f, kUi.textPrimary, fade) + gap;
    if (y < bottom - 30.0f) y = DrawWrapped("En ligne seulement, pas en reseau local. Les voix passent par les serveurs d'Epic Games jusqu'au salon ; chaque jeu ne fait entendre que les joueurs proches ou l'adversaire du kill.", x, y, w, f, kUi.textSecondary, fade);
}

MenuAction HudAndMenus::UpdateVoicePanel(const ControlInput& input, Settings& s, NetSession* net, bool& outClickSfx) {
    bool leave = input.menuBack;
    if (leave) outClickSfx = true;
    const MenuAction act = leave ? MenuAction::None : UpdateVoicePage(VoiceCardArea(ComputeUiMetrics()), input, s, net, outClickSfx, leave);
    if (leave) CloseVoicePanel();
    return act;
}

void HudAndMenus::DrawVoicePanel(const Settings& s, const NetSession* net) const {
    const UiMetrics m = ComputeUiMetrics();
    const Rectangle c = VoiceCard(m, 640.0f, 620.0f);
    DrawRectangle(0, 0, static_cast<int>(m.sw), static_cast<int>(m.sh), WithAlpha(Color{ 3, 5, 12, 190 }, overlayFade_));
    DrawGlassCard(c, 0.05f, Color{ 8, 12, 24, 250 }, Color{ kUi.emerald.r, kUi.emerald.g, kUi.emerald.b, 195 }, kUi.emerald, true, overlayFade_, true);
    DrawCenteredCrisp("VOIX ENTRE LES JOUEURS", c.x + c.width * 0.5f, c.y + std::round(18.0f * m.scale), std::clamp(static_cast<int>(std::round(22.0f * m.scale)), 16, 34), kUi.emerald, overlayFade_, 2);
    DrawVoicePage(VoiceCardArea(m), s, net);
}

// ----------------------------------------------------------------------------
// The question, asked once, in the first online lobby
// ----------------------------------------------------------------------------

bool HudAndMenus::VoiceAsked(const Settings& s, const NetSession& net) const {
    return voiceShot_ == 1 || (s.voiceConsent == 0 && net.GetBackend() == NetBackend::EosP2P && net.IsOnlineActive() && net.GetLocalSlot() >= 0);
}

MenuAction HudAndMenus::UpdateVoiceAsk(const ControlInput& input, Settings& s, bool& outClickSfx) {
    voiceAskTime_ += std::min(GetFrameTime(), 0.05f);
    if (voiceAskTime_ < 0.6f) return MenuAction::None; // Not the key that has just opened the lobby
    const UiMetrics m = ComputeUiMetrics();
    const Rectangle c = VoiceCard(m, 660.0f, 470.0f);
    bool confirm = input.menuConfirm;
    if (input.menuUp)   { voiceAskIdx_ = (voiceAskIdx_ + kVoiceAnswers - 1) % kVoiceAnswers; outClickSfx = true; }
    if (input.menuDown) { voiceAskIdx_ = (voiceAskIdx_ + 1) % kVoiceAnswers; outClickSfx = true; }
    for (int i = 0; i < kVoiceAnswers; ++i) {
        if (!CheckCollisionPointRec(GetMousePosition(), VoiceAnswerRect(c, m.scale, i))) continue;
        if (Vector2LengthSqr(GetMouseDelta()) > 0.25f) voiceAskIdx_ = i;
        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) { voiceAskIdx_ = i; confirm = true; }
    }
    if (input.menuBack) { voiceAskIdx_ = 2; confirm = true; } // Leaving the question is a no
    if (!confirm) return MenuAction::None;
    outClickSfx = true;
    s.voiceMode    = voiceAskIdx_ == 0 ? VoiceMode::PushToTalk : voiceAskIdx_ == 1 ? VoiceMode::Open : VoiceMode::Off;
    s.voiceConsent = voiceAskIdx_ == 2 ? 2 : 1;
    return MenuAction::VoiceChanged;
}

void HudAndMenus::DrawVoiceAsk(const Settings& s) const {
    const UiMetrics m = ComputeUiMetrics();
    const Rectangle c = VoiceCard(m, 660.0f, 470.0f);
    const float sc = m.scale;
    DrawRectangle(0, 0, static_cast<int>(m.sw), static_cast<int>(m.sh), Color{ 3, 5, 12, 205 });
    DrawGlassCard(c, 0.05f, Color{ 8, 12, 24, 252 }, Color{ kUi.emerald.r, kUi.emerald.g, kUi.emerald.b, 195 }, kUi.emerald, true, 1.0f, true);
    DrawCenteredCrisp("PARLER AUX AUTRES JOUEURS ?", c.x + c.width * 0.5f, c.y + std::round(20.0f * sc), std::clamp(static_cast<int>(std::round(22.0f * sc)), 16, 34), kUi.emerald, 1.0f, 2);
    const int   f = std::clamp(static_cast<int>(std::round(14.0f * sc)), 12, 20);
    const float x = c.x + 26.0f, w = c.width - 52.0f, gap = 9.0f * sc;
    float y = c.y + std::round(66.0f * sc);
    y = DrawWrapped("En ligne, on s'entend quand on est proche : fort a cote, plus rien a 90 m.", x, y, w, f, WHITE, 1.0f) + gap;
    y = DrawWrapped("Quand un joueur en detruit un autre, leurs deux micros s'ouvrent 2,5 s, sans touche a tenir. Cela se coupe a part.", x, y, w, f, WHITE, 1.0f) + gap;
    y = DrawWrapped("Un voyant rouge s'affiche tant que votre micro est ouvert, et " + ActionLabel(s, GameAction::CutMic, false) + " le coupe a tout moment.", x, y, w, f, WHITE, 1.0f) + gap;
    y = DrawWrapped("Votre voix passe par les serveurs d'Epic Games jusqu'au salon ; chaque jeu ne la fait entendre qu'aux joueurs concernes.", x, y, w, f, kUi.textSecondary, 1.0f) + gap;
    DrawWrapped("Cette question n'est posee qu'une fois. Tout se change dans Options, onglet Voix.", x, y, w, f, kUi.textSecondary, 1.0f);
    const std::string answers[kVoiceAnswers] = { "OUI, EN TENANT " + ActionLabel(s, GameAction::Talk, IsGamepadAvailable(0)), "OUI, MICRO OUVERT", "NON, SANS VOIX" };
    for (int i = 0; i < kVoiceAnswers; ++i) {
        const Rectangle r = VoiceAnswerRect(c, sc, i);
        const bool sel = i == voiceAskIdx_;
        const Color ac = i == 2 ? kUi.info : kUi.emerald;
        DrawRectangleRounded(r, 0.22f, 5, Color{ ac.r, ac.g, ac.b, static_cast<unsigned char>(sel ? 150 : 40) });
        DrawRectangleRoundedLinesEx(r, 0.22f, 5, sel ? 1.8f : 1.0f, sel ? WHITE : ac);
        DrawCenteredCrisp(answers[i].c_str(), r.x + r.width * 0.5f, r.y + (r.height - static_cast<float>(SnapPixelFont(f + 1))) * 0.5f, f + 1, WHITE, 1.0f, 1);
    }
}

// ----------------------------------------------------------------------------
// Who speaks, and whether the microphone of this player is open
// ----------------------------------------------------------------------------

void HudAndMenus::DrawVoiceStatus(const Settings& s, const NetSession& net, bool inMatch) const {
    const VoiceChat& v = net.Voice();
    const auto& players = net.GetPlayers();
    auto nameOf = [&](int slot) { return slot >= 0 && slot < static_cast<int>(players.size()) && players[static_cast<size_t>(slot)].name[0] ? players[static_cast<size_t>(slot)].name : "PILOTE"; };
    const auto state = net.GetVoiceState();
    const bool shot = voiceShot_ == 3;
    if (!shot && (!VoiceChat::Allowed(s) || state == NetSession::VoiceState::None)) return;

    const UiMetrics m = ComputeUiMetrics();
    const float sc = m.scale, h = std::round(24.0f * sc);
    const int   f = std::clamp(static_cast<int>(std::round(12.0f * sc)), 10, 17);
    const float x = inMatch ? m.pad + std::round(172.0f * sc) + 10.0f : m.pad; // Right of the radar
    float       y = inMatch ? m.sh - m.pad - h : 8.0f;
    auto pill = [&](const char* txt, Color bg, Color border, Color text, bool crossed, bool mic) {
        const float w = h + static_cast<float>(UiMeasureText(txt, f)) + (txt[0] ? 12.0f : 4.0f);
        DrawRectangleRounded({ x, y, w, h }, 0.35f, 6, bg);
        DrawRectangleRoundedLinesEx({ x, y, w, h }, 0.35f, 6, 1.2f, border);
        if (mic) DrawMicIcon(x + h * 0.5f, y + h * 0.5f, h * 0.66f, text, crossed);
        else for (int k = 0; k < 3; ++k) { // Little bars that move: somebody is heard
            const float b = h * (0.22f + 0.30f * std::fabs(std::sin(uiTime_ * 9.0f + static_cast<float>(k) * 1.3f)));
            DrawRectangleRec({ x + h * (0.28f + 0.18f * static_cast<float>(k)), y + (h - b) * 0.5f, h * 0.10f, b }, text);
        }
        UiDrawText(txt, static_cast<int>(x + h + 2.0f), static_cast<int>(y + (h - static_cast<float>(SnapPixelFont(f))) * 0.5f), f, text);
        y += inMatch ? -(h + 4.0f) : h + 4.0f;
    };

    const std::string cut = ActionLabel(s, GameAction::CutMic, false);
    if (shot || v.MicOpen() || v.MicWanted()) pill("MICRO OUVERT", Color{ 190, 22, 26, 235 }, Color{ 255, 150, 140, 255 }, WHITE, false, true);
    else if (state == NetSession::VoiceState::NoMic)   pill("PAS DE MICRO", kUi.bgPanel, kUi.warning, kUi.textSecondary, true, true);
    else if (state == NetSession::VoiceState::Joining) pill("VOIX...", kUi.bgPanel, kUi.borderSubtle, kUi.textMuted, false, true);
    else if (state != NetSession::VoiceState::On)      pill("VOIX INDISPONIBLE", kUi.bgPanel, kUi.borderSubtle, kUi.textMuted, true, true);
    else if (v.MicCut())                               pill(("MICRO COUPE (" + cut + ")").c_str(), kUi.bgPanel, kUi.borderSubtle, kUi.textSecondary, true, true);
    else                                               pill("", kUi.bgPanel, kUi.borderSubtle, kUi.textMuted, false, true); // Closed, ready
    for (int i = 0; i < kVoiceSlots; ++i) if (v.Speaking(i)) pill(nameOf(i), Color{ 10, 46, 34, 225 }, kUi.emerald, kUi.emerald, false, false);
    if (shot) pill("MARTIN", Color{ 10, 46, 34, 225 }, kUi.emerald, kUi.emerald, false, false);

    const int with = shot ? 1 : v.KillPartner();
    if (with < 0 || !inMatch) return;
    const float left = shot ? 0.62f : std::clamp(v.KillLeft() / kVoice.killSec, 0.0f, 1.0f);
    char txt[96];
    std::snprintf(txt, sizeof(txt), "VOIX DIRECTE AVEC %s", shot ? "MARTIN" : nameOf(with));
    const int   kf = std::clamp(static_cast<int>(std::round(17.0f * sc)), 14, 26);
    const float kw = static_cast<float>(UiMeasureText(txt, kf)) + 64.0f * sc, kh = std::round(38.0f * sc), kx = (m.sw - kw) * 0.5f, ky = m.sh * 0.70f;
    DrawRectangleRounded({ kx, ky, kw, kh }, 0.3f, 6, Color{ 150, 16, 22, 232 });
    DrawRectangleRoundedLinesEx({ kx, ky, kw, kh }, 0.3f, 6, 1.4f, Color{ 255, 150, 140, 255 });
    DrawMicIcon(kx + 22.0f * sc, ky + kh * 0.46f, kh * 0.58f, WHITE, false);
    UiDrawText(txt, static_cast<int>(kx + 44.0f * sc), static_cast<int>(ky + (kh - static_cast<float>(SnapPixelFont(kf))) * 0.5f - 2.0f), kf, WHITE);
    DrawRectangleRec({ kx + 10.0f, ky + kh - 6.0f, (kw - 20.0f) * left, 3.0f }, WHITE);
}

} // namespace game