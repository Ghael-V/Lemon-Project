// SPDX-FileCopyrightText: Copyright 2026 Iron Lemon
// SPDX-License-Identifier: GPL-3.0-or-later

package dev.ironlemon.ironlemon_emulator.ui.modern

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawing
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.layout.windowInsetsPadding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.BasicText
import androidx.compose.foundation.text.BasicTextField
import androidx.compose.foundation.verticalScroll
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.SolidColor
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalLifecycleOwner
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.repeatOnLifecycle
import dev.ironlemon.ironlemon_emulator.BuildConfig
import dev.ironlemon.ironlemon_emulator.R
import dev.ironlemon.ironlemon_emulator.online.FriendLists
import dev.ironlemon.ironlemon_emulator.online.OnlineBan
import dev.ironlemon.ironlemon_emulator.online.OnlineFriend
import dev.ironlemon.ironlemon_emulator.online.OnlineIdentity
import dev.ironlemon.ironlemon_emulator.online.OnlineInvite
import dev.ironlemon.ironlemon_emulator.online.OnlineRoom
import dev.ironlemon.ironlemon_emulator.online.OnlineSession
import dev.ironlemon.ironlemon_emulator.online.PublicRoom
import java.text.DateFormat
import java.util.Date
import kotlinx.coroutines.delay

class OnlineActions(
    val onBack: () -> Unit,
    val onCreate: (maxMembers: Int, password: String, cheatsAllowed: Boolean, public: Boolean, name: String) -> Unit,
    val onJoin: (code: String, password: String) -> Unit,
    val onLeave: () -> Unit,
    val onCopyCode: (String) -> Unit,
    val onRenameProfile: (String) -> Unit,
    val onServer: (String) -> Unit,
    val onEnable: () -> Unit,
    val onDeleteData: () -> Unit,
    val onPrivacyPolicy: () -> Unit,
    val onAddFriend: (code: String) -> Unit,
    val onAnswerRequest: (code: String, accept: Boolean) -> Unit,
    val onRemoveFriend: (code: String) -> Unit,
    val onBlock: (code: String) -> Unit,
    val onUnblock: (code: String) -> Unit,
    val onAppearOffline: (Boolean) -> Unit,
    val onHideGame: (Boolean) -> Unit,
    val onHideRanking: (Boolean) -> Unit,
    val onDeleteRanking: () -> Unit,
    val onInvite: (code: String) -> Unit,
    val onAcceptInvite: (OnlineInvite) -> Unit,
    val onDeclineInvite: (OnlineInvite) -> Unit,
    val onBanInfo: (url: String) -> Unit,
    val onRefreshLobby: () -> Unit,
    val onJoinPublic: (PublicRoom, password: String) -> Unit,
    val onReport: (code: String, block: Boolean) -> Unit,
    val onReportRoom: (roomId: String, block: Boolean) -> Unit,
    val onBlockRoom: (roomId: String) -> Unit,
    val onUnblockRef: (ref: String) -> Unit
)

class OnlineUiState(
    val room: OnlineSession.Room?,
    val connection: OnlineRoom.State,
    val members: List<OnlineRoom.Member>,
    val busy: Boolean,
    val notice: OnlineSession.Notice?,
    val nickname: String,
    val server: String,
    val enabled: Boolean,
    val ban: OnlineBan?,
    val friendCode: String?,
    val friends: FriendLists,
    val privacy: OnlineSession.Privacy,
    val invites: List<OnlineInvite>,
    val lobby: List<PublicRoom>
)

/**
 * Lemon Online, phase 1: create a room or join one with its code, then see who is in it.
 * The same file lives in Lemon and Iron Lemon: it only uses each app's button, icon button,
 * colours and type, and keeps its own page, text field and button row below.
 */
@Composable
fun ModernOnlineScreen(state: OnlineUiState, actions: OnlineActions) {
    val scroll = rememberScrollState()
    // Notices are drawn at the top: bring them into view, or an error after pressing a button
    // further down (create, join) would go unseen.
    LaunchedEffect(state.notice) {
        if (state.notice != null) scroll.animateScrollTo(0)
    }
    OnlinePage(stringResource(R.string.online_title), actions.onBack) {
        Column(
            Modifier
                .fillMaxWidth()
                .verticalScroll(scroll)
                .padding(horizontal = 24.dp, vertical = 8.dp),
            horizontalAlignment = Alignment.CenterHorizontally
        ) {
            Column(Modifier.widthIn(max = 720.dp), verticalArrangement = Arrangement.spacedBy(14.dp)) {
                val ban = state.ban.takeIf { state.enabled }
                // The ban has its own section below: the error that told us about it adds nothing.
                state.notice?.takeUnless { it == OnlineSession.Notice.Service("banned") }?.let { NoticeText(it) }
                if (state.enabled && state.invites.isNotEmpty()) {
                    InvitesSection(state.invites, actions)
                }
                val room = state.room
                if (room == null && !state.enabled) {
                    ConsentContent(state, actions)
                } else if (ban != null) {
                    BanContent(ban, state, actions)
                } else if (room == null) {
                    LobbyContent(state, actions)
                } else {
                    RoomContent(room, state, actions)
                }
                Spacer(Modifier.height(24.dp))
            }
        }
    }
}

/** What a banned account sees instead of everything else: why, whom to ask, and its data. */
@Composable
private fun BanContent(ban: OnlineBan, state: OnlineUiState, actions: OnlineActions) {
    val body = IronLemonType.Body.copy(fontSize = 15.sp)
    Section(stringResource(R.string.online_ban_title)) {
        BasicText(
            OnlineSession.banText(LocalContext.current, ban),
            style = IronLemonType.Button.copy(color = IronLemonColors.Red)
        )
        if (ban.since > 0) {
            val date = DateFormat.getDateInstance(DateFormat.LONG).format(Date(ban.since * 1000))
            BasicText(stringResource(R.string.online_ban_since, date), style = body)
        }
        BasicText(stringResource(R.string.online_ban_effect), style = body)
        if (ban.infoUrl.startsWith("https://")) {
            BasicText(stringResource(R.string.online_ban_more_info), style = body)
            OnlineButtonRow {
                IronLemonButton(text = stringResource(R.string.online_ban_open_discord), primary = true) {
                    actions.onBanInfo(ban.infoUrl)
                }
            }
        }
    }
    state.friendCode?.let { FriendCodeSection(it, actions) }
    BasicText(stringResource(R.string.online_ban_data_note), style = body)
    DeleteDataSection(state, actions)
}

@Composable
private fun FriendCodeSection(friendCode: String, actions: OnlineActions) {
    Section(stringResource(R.string.online_friend_code)) {
        Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(16.dp)) {
            BasicText(
                OnlineIdentity.display(friendCode),
                style = IronLemonType.Display.copy(fontSize = 26.sp, letterSpacing = 2.sp),
                modifier = Modifier.weight(1f)
            )
            IronLemonIconButton(R.drawable.ic_share, stringResource(R.string.online_copy_friend_code)) {
                actions.onCopyCode(OnlineIdentity.display(friendCode))
            }
        }
    }
}

@Composable
private fun LobbyContent(state: OnlineUiState, actions: OnlineActions) {
    var players by remember { mutableIntStateOf(8) }
    var createPassword by remember { mutableStateOf("") }
    var allowCheats by remember { mutableStateOf(false) }
    var makePublic by remember { mutableStateOf(false) }
    var roomName by remember { mutableStateOf("") }
    var code by remember { mutableStateOf("") }
    var joinPassword by remember { mutableStateOf("") }
    var server by remember { mutableStateOf(state.server) }

    BasicText(stringResource(R.string.online_intro), style = IronLemonType.Body.copy(fontSize = 15.sp))

    state.friendCode?.let { FriendCodeSection(it, actions) }

    Section(stringResource(R.string.online_nickname)) {
        ProfileName(state, actions)
    }

    FriendsSection(state, actions)

    PartHeading(stringResource(R.string.online_games_title), stringResource(R.string.online_games_body))
    Section(stringResource(R.string.online_games_supported)) {
        ONLINE_GAMES.forEach { game ->
            BasicText("• $game", style = IronLemonType.Body.copy(fontSize = 15.sp))
        }
    }

    PartHeading(stringResource(R.string.online_lan_title), stringResource(R.string.online_lan_body))
    Section(stringResource(R.string.online_create_room)) {
        FieldLabel(stringResource(R.string.online_players))
        PlayerCountPicker(players) { players = it }
        FieldLabel(stringResource(R.string.online_password_optional))
        OnlineTextField(createPassword, { createPassword = it.take(64) })
        OnlineSwitchRow(
            stringResource(R.string.online_allow_cheats),
            stringResource(R.string.online_allow_cheats_hint),
            allowCheats
        ) { allowCheats = it }
        OnlineSwitchRow(
            stringResource(R.string.online_public_room),
            stringResource(R.string.online_public_room_hint),
            makePublic
        ) { makePublic = it }
        if (makePublic) {
            FieldLabel(stringResource(R.string.online_room_name_optional))
            OnlineTextField(roomName, { roomName = utf8Prefix(it, 32) })
        }
        OnlineButtonRow {
            IronLemonButton(
                text = stringResource(R.string.online_create_room),
                primary = true,
                iconRes = R.drawable.ic_multiplayer
            ) { if (!state.busy) actions.onCreate(players, createPassword, allowCheats, makePublic, roomName) }
        }
    }

    Section(stringResource(R.string.online_join_with_code)) {
        FieldLabel(stringResource(R.string.online_room_code))
        OnlineTextField(code, { value ->
            code = value.uppercase().filter { it.isLetterOrDigit() }.take(6)
        })
        FieldLabel(stringResource(R.string.online_password_optional))
        OnlineTextField(joinPassword, { joinPassword = it.take(64) })
        OnlineButtonRow {
            IronLemonButton(text = stringResource(R.string.online_join), primary = true) {
                if (!state.busy && code.length == 6) actions.onJoin(code, joinPassword)
            }
        }
    }

    if (state.busy) {
        BasicText(stringResource(R.string.online_connecting), style = IronLemonType.Button)
    }

    PublicLobbySection(state, actions)

    // Debug builds only: point the app at a local or test service by hand.
    if (BuildConfig.DEBUG) {
        Section(stringResource(R.string.online_server)) {
            OnlineTextField(server, {
                server = it
                actions.onServer(it)
            })
        }
    }

    PrivacySection(state, actions)

    DeleteDataSection(state, actions)
}

/** Requests to answer, friends with what they are doing, requests we sent, and "add a friend". */
@Composable
private fun FriendsSection(state: OnlineUiState, actions: OnlineActions) {
    val lists = state.friends
    var code by remember { mutableStateOf("") }
    var expanded by remember { mutableStateOf<String?>(null) }

    Section(stringResource(R.string.online_friends, lists.friends.size)) {
        for (request in lists.incoming) {
            PersonRow(request, stringResource(R.string.online_friend_wants_you)) {
                OnlineButtonRow {
                    IronLemonButton(text = stringResource(R.string.online_decline)) {
                        actions.onAnswerRequest(request.code, false)
                    }
                    IronLemonButton(text = stringResource(R.string.online_accept), primary = true) {
                        actions.onAnswerRequest(request.code, true)
                    }
                }
            }
        }

        if (lists.friends.isEmpty() && lists.incoming.isEmpty()) {
            BasicText(
                stringResource(R.string.online_no_friends),
                style = IronLemonType.Body.copy(fontSize = 14.sp, color = IronLemonColors.TextMuted)
            )
        }
        for (friend in lists.friends.sortedWith(compareBy({ stateOrder(it.state) }, { it.nickname }))) {
            val open = expanded == friend.code
            PersonRow(friend, presenceText(friend), onClick = {
                expanded = if (open) null else friend.code
            }) {
                if (open) {
                    OnlineButtonRow {
                        IronLemonButton(text = stringResource(R.string.online_block)) {
                            actions.onBlock(friend.code)
                        }
                        IronLemonButton(text = stringResource(R.string.online_remove_friend)) {
                            actions.onRemoveFriend(friend.code)
                        }
                    }
                }
            }
        }

        for (sent in lists.outgoing) {
            PersonRow(sent, stringResource(R.string.online_request_pending)) {
                OnlineButtonRow {
                    IronLemonButton(text = stringResource(R.string.online_cancel_request)) {
                        actions.onRemoveFriend(sent.code)
                    }
                }
            }
        }

        FieldLabel(stringResource(R.string.online_add_friend))
        OnlineTextField(code, { value -> code = value.filter { it.isDigit() || it == '-' || it.isLetter() }.take(20) })
        OnlineButtonRow {
            IronLemonButton(text = stringResource(R.string.online_send_request), primary = true) {
                if (code.isNotBlank()) {
                    actions.onAddFriend(code)
                    code = ""
                }
            }
        }
    }
}

/**
 * A member of the room. Tapping someone else (with a friend code) offers add as friend, block and
 * report; report asks once more before it is sent.
 */
@Composable
private fun MemberRow(member: OnlineRoom.Member, state: OnlineUiState, actions: OnlineActions) {
    var open by remember { mutableStateOf(false) }
    var confirmReport by remember { mutableStateOf(false) }
    val code = member.code
    val other = code != null && code != state.friendCode
    Column(
        Modifier
            .fillMaxWidth()
            .clip(RoundedCornerShape(14.dp))
            .then(if (other) Modifier.clickable { open = !open; confirmReport = false } else Modifier)
            .padding(vertical = 4.dp),
        verticalArrangement = Arrangement.spacedBy(8.dp)
    ) {
        Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(12.dp)) {
            Box(
                Modifier.size(10.dp).clip(CircleShape).background(
                    if (member.game.isEmpty()) IronLemonColors.TextMuted else IronLemonColors.Lemon
                )
            )
            Column {
                BasicText(member.nickname, style = IronLemonType.Button)
                BasicText(
                    member.game.ifEmpty { stringResource(R.string.online_not_playing) },
                    style = IronLemonType.Body.copy(fontSize = 13.sp, color = IronLemonColors.TextMuted)
                )
            }
        }
        if (open && code != null) {
            if (!confirmReport) {
                OnlineButtonRow {
                    IronLemonButton(text = stringResource(R.string.online_report)) { confirmReport = true }
                    IronLemonButton(text = stringResource(R.string.online_block)) {
                        actions.onBlock(code)
                        open = false
                    }
                    if (state.friends.friends.none { it.code == code }) {
                        IronLemonButton(text = stringResource(R.string.online_add_as_friend), primary = true) {
                            actions.onAddFriend(code)
                            open = false
                        }
                    }
                }
            } else {
                BasicText(
                    stringResource(R.string.online_report_confirm, member.nickname),
                    style = IronLemonType.Body.copy(fontSize = 14.sp)
                )
                OnlineButtonRow {
                    IronLemonButton(text = stringResource(android.R.string.cancel)) { confirmReport = false }
                    IronLemonButton(text = stringResource(R.string.online_report_and_block)) {
                        actions.onReport(code, true)
                        open = false
                    }
                    IronLemonButton(text = stringResource(R.string.online_report), primary = true) {
                        actions.onReport(code, false)
                        open = false
                    }
                }
            }
        }
    }
}

/**
 * Public rooms anyone can join, refreshed every 15 s while the screen is in front. Tapping one
 * opens it: the password field when it has one, Join, and Report or Block for its host.
 */
@Composable
private fun PublicLobbySection(state: OnlineUiState, actions: OnlineActions) {
    val lifecycle = LocalLifecycleOwner.current.lifecycle
    LaunchedEffect(lifecycle) {
        lifecycle.repeatOnLifecycle(Lifecycle.State.STARTED) {
            while (true) {
                actions.onRefreshLobby()
                delay(15_000)
            }
        }
    }
    var open by remember { mutableStateOf<String?>(null) }
    var password by remember { mutableStateOf("") }
    var confirmReport by remember { mutableStateOf(false) }
    Section(stringResource(R.string.online_public_rooms)) {
        if (state.lobby.isEmpty()) {
            BasicText(
                stringResource(R.string.online_no_public_rooms),
                style = IronLemonType.Body.copy(fontSize = 14.sp, color = IronLemonColors.TextMuted)
            )
        }
        for (room in state.lobby) {
            val expanded = open == room.roomId
            Column(
                Modifier
                    .fillMaxWidth()
                    .clip(RoundedCornerShape(14.dp))
                    .clickable {
                        open = if (expanded) null else room.roomId
                        password = ""
                        confirmReport = false
                    }
                    .padding(vertical = 4.dp),
                verticalArrangement = Arrangement.spacedBy(8.dp)
            ) {
                Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(12.dp)) {
                    Column(Modifier.weight(1f)) {
                        BasicText(
                            room.name.ifEmpty { stringResource(R.string.online_room_of, room.hostNickname) },
                            style = IronLemonType.Button,
                            maxLines = 1,
                            overflow = TextOverflow.Ellipsis
                        )
                        BasicText(
                            listOfNotNull(
                                room.titleName.ifEmpty { null },
                                if (room.hasPassword) stringResource(R.string.online_has_password) else null,
                                if (room.cheatsAllowed) stringResource(R.string.online_cheats_on_short) else null
                            ).joinToString(" · ").ifEmpty { stringResource(R.string.online_any_game) },
                            style = IronLemonType.Body.copy(fontSize = 13.sp, color = IronLemonColors.TextMuted),
                            maxLines = 1,
                            overflow = TextOverflow.Ellipsis
                        )
                    }
                    BasicText(
                        if (room.full) {
                            stringResource(R.string.online_room_full_short)
                        } else {
                            "${room.members}/${room.maxMembers}"
                        },
                        style = IronLemonType.Button.copy(
                            color = if (room.full) IronLemonColors.TextMuted else IronLemonColors.Lemon
                        )
                    )
                }
                if (expanded && confirmReport) {
                    BasicText(
                        stringResource(
                            R.string.online_report_confirm,
                            room.hostNickname.ifEmpty { room.name }
                        ),
                        style = IronLemonType.Body.copy(fontSize = 14.sp)
                    )
                    OnlineButtonRow {
                        IronLemonButton(text = stringResource(android.R.string.cancel)) {
                            confirmReport = false
                        }
                        IronLemonButton(text = stringResource(R.string.online_report_and_block)) {
                            actions.onReportRoom(room.roomId, true)
                            open = null
                        }
                        IronLemonButton(text = stringResource(R.string.online_report), primary = true) {
                            actions.onReportRoom(room.roomId, false)
                            open = null
                        }
                    }
                } else if (expanded) {
                    if (room.hasPassword && !room.full) {
                        FieldLabel(stringResource(R.string.online_password))
                        OnlineTextField(password, { password = it.take(64) })
                    }
                    OnlineButtonRow {
                        IronLemonButton(text = stringResource(R.string.online_report)) {
                            confirmReport = true
                        }
                        IronLemonButton(text = stringResource(R.string.online_block)) {
                            actions.onBlockRoom(room.roomId)
                            open = null
                        }
                        if (!room.full) {
                            IronLemonButton(text = stringResource(R.string.online_join), primary = true) {
                                if (!state.busy) actions.onJoinPublic(room, password)
                            }
                        }
                    }
                }
            }
        }
    }
}

/** The longest start of [text] that fits in [max] bytes of UTF-8 (the service's limit for names). */
private fun utf8Prefix(text: String, max: Int): String {
    val out = StringBuilder()
    var bytes = 0
    var i = 0
    while (i < text.length) {
        val cp = text.codePointAt(i)
        val size = String(Character.toChars(cp)).toByteArray(Charsets.UTF_8).size
        if (bytes + size > max) break
        out.appendCodePoint(cp)
        bytes += size
        i += Character.charCount(cp)
    }
    return out.toString()
}

/** Friends' invitations: accept goes straight into their room. */
@Composable
private fun InvitesSection(invites: List<OnlineInvite>, actions: OnlineActions) {
    val context = LocalContext.current
    Section(stringResource(R.string.online_invites)) {
        for (invite in invites) {
            Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                BasicText(OnlineSession.inviteText(context, invite), style = IronLemonType.Button)
                OnlineButtonRow {
                    IronLemonButton(text = stringResource(R.string.online_decline)) {
                        actions.onDeclineInvite(invite)
                    }
                    IronLemonButton(text = stringResource(R.string.online_accept), primary = true) {
                        actions.onAcceptInvite(invite)
                    }
                }
            }
        }
    }
}

/**
 * In a room: friends to invite, those playing or online first. Friends already in the room are
 * left out, and the section with them when all of them are.
 */
@Composable
private fun InviteFriendsSection(state: OnlineUiState, actions: OnlineActions) {
    var invited by remember { mutableStateOf(setOf<String>()) }
    val inRoom = state.members.mapNotNull { it.code }.toSet()
    val friends = state.friends.friends
        .filter { it.code !in inRoom }
        .sortedWith(compareBy({ stateOrder(it.state) }, { it.nickname }))
    if (friends.isEmpty() && state.friends.friends.isNotEmpty()) return
    Section(stringResource(R.string.online_invite_friends)) {
        if (friends.isEmpty()) {
            BasicText(
                stringResource(R.string.online_no_friends_to_invite),
                style = IronLemonType.Body.copy(fontSize = 14.sp, color = IronLemonColors.TextMuted)
            )
        }
        for (friend in friends) {
            PersonRow(friend, presenceText(friend)) {
                OnlineButtonRow {
                    val done = friend.code in invited
                    IronLemonButton(
                        text = stringResource(if (done) R.string.online_invited else R.string.online_invite),
                        primary = !done
                    ) {
                        if (!done) {
                            invited = invited + friend.code
                            actions.onInvite(friend.code)
                        }
                    }
                }
            }
        }
    }
}

/** What friends see of us, and the people we blocked. */
@Composable
private fun PrivacySection(state: OnlineUiState, actions: OnlineActions) {
    Section(stringResource(R.string.online_privacy)) {
        OnlineSwitchRow(
            stringResource(R.string.online_appear_offline),
            stringResource(R.string.online_appear_offline_hint),
            state.privacy.appearOffline,
            actions.onAppearOffline
        )
        OnlineSwitchRow(
            stringResource(R.string.online_hide_game),
            stringResource(R.string.online_hide_game_hint),
            state.privacy.hideGame,
            actions.onHideGame
        )
        OnlineSwitchRow(
            stringResource(R.string.online_hide_ranking),
            stringResource(R.string.online_hide_ranking_hint),
            state.privacy.hideRanking,
            actions.onHideRanking
        )
        if (state.friends.blocked.isNotEmpty()) {
            FieldLabel(stringResource(R.string.online_blocked))
            for (person in state.friends.blocked) {
                val hidden = person.code.isEmpty()
                PersonRow(
                    person,
                    if (hidden) {
                        stringResource(R.string.online_blocked_from_lobby)
                    } else {
                        OnlineIdentity.display(person.code)
                    }
                ) {
                    OnlineButtonRow {
                        IronLemonButton(text = stringResource(R.string.online_unblock)) {
                            if (hidden) actions.onUnblockRef(person.ref) else actions.onUnblock(person.code)
                        }
                    }
                }
            }
        }
    }
}

private fun stateOrder(state: String) = when (state) {
    "playing" -> 0
    "online" -> 1
    else -> 2
}

@Composable
private fun presenceText(friend: OnlineFriend): String {
    val base = when (friend.state) {
        "playing" -> if (friend.titleName.isNotEmpty()) {
            stringResource(R.string.online_playing_title, friend.titleName)
        } else {
            stringResource(R.string.online_playing)
        }
        "online" -> stringResource(R.string.online_state_online)
        else -> stringResource(R.string.online_state_offline)
    }
    return if (friend.roomId.isNotEmpty()) base + " · " + stringResource(R.string.online_in_a_room) else base
}

/** A person: presence dot, nickname, one line under it, and whatever [below] adds. */
@Composable
private fun PersonRow(
    person: OnlineFriend,
    detail: String,
    onClick: (() -> Unit)? = null,
    below: @Composable () -> Unit = {}
) {
    Column(
        Modifier
            .fillMaxWidth()
            .clip(RoundedCornerShape(14.dp))
            .then(if (onClick != null) Modifier.clickable(onClick = onClick) else Modifier)
            .padding(vertical = 4.dp),
        verticalArrangement = Arrangement.spacedBy(8.dp)
    ) {
        Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(12.dp)) {
            Box(
                Modifier.size(10.dp).clip(CircleShape).background(
                    when (person.state) {
                        "playing" -> IronLemonColors.Lemon
                        "online" -> IronLemonColors.Text
                        else -> IronLemonColors.TextMuted.copy(alpha = 0.5f)
                    }
                )
            )
            Column(Modifier.weight(1f)) {
                BasicText(
                    person.nickname.ifEmpty { OnlineIdentity.display(person.code) },
                    style = IronLemonType.Button,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis
                )
                BasicText(
                    detail,
                    style = IronLemonType.Body.copy(fontSize = 13.sp, color = IronLemonColors.TextMuted),
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis
                )
            }
        }
        below()
    }
}

/** First run: what Lemon Online keeps, and nothing goes to the service until the button. */
@Composable
private fun ConsentContent(state: OnlineUiState, actions: OnlineActions) {
    BasicText(stringResource(R.string.online_intro), style = IronLemonType.Body.copy(fontSize = 15.sp))

    Section(stringResource(R.string.online_enable_title)) {
        BasicText(stringResource(R.string.online_enable_body), style = IronLemonType.Body.copy(fontSize = 15.sp))
        FieldLabel(stringResource(R.string.online_nickname))
        ProfileName(state, actions)
        OnlineButtonRow {
            IronLemonButton(
                text = stringResource(R.string.online_privacy_policy),
                onClick = actions.onPrivacyPolicy
            )
            IronLemonButton(text = stringResource(R.string.online_enable_button), primary = true) {
                if (!state.busy) actions.onEnable()
            }
        }
        if (state.busy) {
            BasicText(stringResource(R.string.online_enable_busy), style = IronLemonType.Button)
        }
    }
}

/** The privacy policy's promise: everything the service keeps can be erased from here. */
@Composable
private fun DeleteDataSection(state: OnlineUiState, actions: OnlineActions) {
    var confirming by remember { mutableStateOf(false) }
    var confirmingRanking by remember { mutableStateOf(false) }
    Section(stringResource(R.string.online_your_data)) {
        if (confirmingRanking) {
            BasicText(stringResource(R.string.online_delete_ranking_confirm), style = IronLemonType.Body)
            OnlineButtonRow {
                IronLemonButton(text = stringResource(android.R.string.cancel)) { confirmingRanking = false }
                IronLemonButton(text = stringResource(R.string.online_delete_data_yes), primary = true) {
                    confirmingRanking = false
                    actions.onDeleteRanking()
                }
            }
        } else {
            OnlineButtonRow {
                IronLemonButton(text = stringResource(R.string.online_delete_ranking)) {
                    confirmingRanking = true
                }
            }
        }
        if (!confirming) {
            OnlineButtonRow {
                IronLemonButton(text = stringResource(R.string.online_delete_data)) { confirming = true }
            }
        } else {
            BasicText(stringResource(R.string.online_delete_data_confirm), style = IronLemonType.Body)
            OnlineButtonRow {
                IronLemonButton(text = stringResource(android.R.string.cancel)) { confirming = false }
                IronLemonButton(text = stringResource(R.string.online_delete_data_yes), primary = true) {
                    if (!state.busy) {
                        confirming = false
                        actions.onDeleteData()
                    }
                }
            }
        }
    }
}

@Composable
private fun RoomContent(room: OnlineSession.Room, state: OnlineUiState, actions: OnlineActions) {
    val connected = state.connection == OnlineRoom.State.Joined ||
        state.connection == OnlineRoom.State.Moderator
    Section(stringResource(R.string.online_room_code)) {
        Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(16.dp)) {
            BasicText(
                room.code,
                style = IronLemonType.Display.copy(fontSize = 40.sp, letterSpacing = 6.sp),
                modifier = Modifier.weight(1f)
            )
            IronLemonIconButton(R.drawable.ic_share, stringResource(R.string.online_copy_code)) {
                actions.onCopyCode(room.code)
            }
        }
        BasicText(
            stringResource(if (connected) R.string.online_connected else R.string.online_connecting),
            style = IronLemonType.Body.copy(
                color = if (connected) IronLemonColors.Lemon else IronLemonColors.TextMuted
            )
        )
        BasicText(
            stringResource(
                if (room.cheatsAllowed) R.string.online_cheats_allowed else R.string.online_cheats_blocked
            ),
            style = IronLemonType.Body.copy(fontSize = 14.sp, color = IronLemonColors.TextMuted)
        )
        if (room.public) {
            BasicText(
                stringResource(R.string.online_room_is_public),
                style = IronLemonType.Body.copy(fontSize = 14.sp, color = IronLemonColors.TextMuted)
            )
        }
    }

    Section(stringResource(R.string.online_members, state.members.size, room.maxMembers)) {
        if (state.members.isEmpty()) {
            BasicText(stringResource(R.string.online_connecting), style = IronLemonType.Body)
        }
        for (member in state.members) {
            MemberRow(member, state, actions)
        }
    }

    InviteFriendsSection(state, actions)

    BasicText(stringResource(R.string.online_room_hint), style = IronLemonType.Body.copy(fontSize = 14.sp))
    OnlineButtonRow {
        IronLemonButton(text = stringResource(R.string.online_leave), onClick = actions.onLeave)
    }
}

@Composable
private fun Section(title: String, content: @Composable ColumnScope.() -> Unit) {
    val shape = RoundedCornerShape(22.dp)
    Column(
        Modifier
            .fillMaxWidth()
            .clip(shape)
            .background(IronLemonColors.Surface)
            .border(1.dp, IronLemonColors.Outline.copy(alpha = 0.6f), shape)
            .padding(horizontal = 20.dp, vertical = 16.dp),
        verticalArrangement = Arrangement.spacedBy(10.dp)
    ) {
        BasicText(title, style = IronLemonType.Button.copy(fontSize = 17.sp))
        content()
    }
}

/** Games whose own online mode is played on our Lemon NEX servers. */
private val ONLINE_GAMES = listOf("Mario Kart 8 Deluxe", "Super Mario Maker 2")

/** Starts one of the two parts of Lemon Online: its name in large type, and what it is for. */
@Composable
private fun PartHeading(title: String, body: String) {
    Column(
        Modifier.fillMaxWidth().padding(top = 12.dp),
        verticalArrangement = Arrangement.spacedBy(6.dp)
    ) {
        BasicText(title, style = IronLemonType.Display.copy(fontSize = 24.sp))
        BasicText(body, style = IronLemonType.Body.copy(fontSize = 15.sp))
    }
}

/** The name others see is the console profile's: shown here, and renamed here. */
@Composable
private fun ProfileName(state: OnlineUiState, actions: OnlineActions) {
    var editing by remember { mutableStateOf(false) }
    var draft by remember { mutableStateOf(state.nickname) }
    if (editing) {
        OnlineTextField(draft, { draft = it })
        OnlineButtonRow {
            IronLemonButton(text = stringResource(android.R.string.cancel)) { editing = false }
            IronLemonButton(text = stringResource(R.string.online_save_name), primary = true) {
                if (draft.isNotBlank()) {
                    actions.onRenameProfile(draft)
                    editing = false
                }
            }
        }
    } else {
        Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(16.dp)) {
            BasicText(
                state.nickname,
                style = IronLemonType.Display.copy(fontSize = 20.sp),
                modifier = Modifier.weight(1f)
            )
            IronLemonButton(text = stringResource(R.string.online_change_name)) {
                draft = state.nickname
                editing = true
            }
        }
    }
    BasicText(stringResource(R.string.online_name_from_profile), style = IronLemonType.Body.copy(fontSize = 13.sp))
}

@Composable
private fun FieldLabel(text: String) {
    BasicText(text.uppercase(), style = IronLemonType.Label)
}

@Composable
private fun NoticeText(notice: OnlineSession.Notice) {
    val text = when (notice) {
        is OnlineSession.Notice.Service -> when (notice.code) {
            "network" -> stringResource(R.string.online_error_network)
            "room_not_found" -> stringResource(R.string.online_error_room_not_found)
            "wrong_password" -> stringResource(R.string.online_error_wrong_password)
            "rate_limited" -> stringResource(R.string.online_error_rate_limited)
            "no_capacity" -> stringResource(R.string.online_error_no_capacity)
            "unauthorized" -> stringResource(R.string.online_error_unauthorized)
            "bad_friend_code" -> stringResource(R.string.online_error_bad_friend_code)
            "own_friend_code" -> stringResource(R.string.online_error_own_friend_code)
            "user_not_found" -> stringResource(R.string.online_error_user_not_found)
            "blocked" -> stringResource(R.string.online_error_blocked)
            "friend_limit" -> stringResource(R.string.online_error_friend_limit)
            "not_friends" -> stringResource(R.string.online_error_not_friends)
            "invite_not_found" -> stringResource(R.string.online_error_invite_not_found)
            "room_closed" -> stringResource(R.string.online_error_room_closed)
            "identity_required" -> stringResource(R.string.online_error_unauthorized)
            "too_many_public_rooms" -> stringResource(R.string.online_error_too_many_public_rooms)
            "suspended" -> stringResource(R.string.online_error_suspended)
            "identity", "code_taken" -> stringResource(R.string.online_error_identity)
            else -> stringResource(R.string.online_error_service, notice.code)
        }
        is OnlineSession.Notice.Connection -> when (notice.error) {
            OnlineRoom.Error.CouldNotConnect -> stringResource(R.string.online_error_could_not_connect)
            OnlineRoom.Error.RoomIsFull -> stringResource(R.string.online_error_room_full)
            OnlineRoom.Error.LostConnection -> stringResource(R.string.online_error_lost_connection)
            OnlineRoom.Error.HostKicked, OnlineRoom.Error.HostBanned ->
                stringResource(R.string.online_error_removed)
            OnlineRoom.Error.WrongPassword -> stringResource(R.string.online_error_ticket)
            OnlineRoom.Error.WrongVersion -> stringResource(R.string.online_error_version)
            else -> stringResource(R.string.online_error_service, notice.error.name)
        }
        is OnlineSession.Notice.Info -> when (notice.code) {
            "accepted", "already_friends" -> stringResource(R.string.online_friend_now_friends)
            "invited" -> stringResource(R.string.online_invite_sent)
            "reported" -> stringResource(R.string.online_reported)
            "leaderboard_deleted" -> stringResource(R.string.online_ranking_deleted)
            "open_game" -> stringResource(R.string.online_invite_open_game, notice.detail)
            "game_missing" -> stringResource(R.string.online_invite_game_missing, notice.detail)
            else -> stringResource(R.string.online_friend_request_sent)
        }
    }
    val good = notice is OnlineSession.Notice.Info
    val shape = RoundedCornerShape(18.dp)
    BasicText(
        text,
        style = IronLemonType.Button.copy(color = IronLemonColors.Text),
        modifier = Modifier
            .fillMaxWidth()
            .clip(shape)
            .background((if (good) IronLemonColors.Lemon else IronLemonColors.Red).copy(alpha = 0.18f))
            .border(1.dp, (if (good) IronLemonColors.Lemon else IronLemonColors.Red).copy(alpha = 0.6f), shape)
            .padding(horizontal = 18.dp, vertical = 12.dp)
    )
}

@Composable
private fun OnlinePage(title: String, onBack: () -> Unit, content: @Composable ColumnScope.() -> Unit) {
    Column(
        Modifier
            .fillMaxSize()
            .background(IronLemonColors.Background)
            .windowInsetsPadding(WindowInsets.safeDrawing)
    ) {
        Row(
            Modifier.fillMaxWidth().padding(start = 16.dp, end = 24.dp, top = 16.dp, bottom = 8.dp),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(16.dp)
        ) {
            IronLemonIconButton(R.drawable.ic_back, stringResource(R.string.back), onClick = onBack)
            BasicText(
                title,
                style = IronLemonType.Display,
                maxLines = 1,
                overflow = TextOverflow.Ellipsis,
                modifier = Modifier.weight(1f)
            )
        }
        content()
    }
}

@Composable
private fun OnlineTextField(value: String, onValueChange: (String) -> Unit) {
    val shape = RoundedCornerShape(16.dp)
    BasicTextField(
        value = value,
        onValueChange = onValueChange,
        singleLine = true,
        textStyle = IronLemonType.Button,
        cursorBrush = SolidColor(IronLemonColors.Lemon),
        modifier = Modifier
            .fillMaxWidth()
            .clip(shape)
            .background(IronLemonColors.SurfaceRaised)
            .border(1.dp, IronLemonColors.Outline, shape)
            .padding(horizontal = 18.dp, vertical = 14.dp)
    )
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun OnlineButtonRow(content: @Composable () -> Unit) {
    FlowRow(
        Modifier.fillMaxWidth(),
        horizontalArrangement = Arrangement.spacedBy(12.dp, Alignment.End),
        verticalArrangement = Arrangement.spacedBy(12.dp)
    ) { content() }
}

/** A label with a short explanation and an on/off switch; the whole row toggles it. */
@Composable
private fun OnlineSwitchRow(
    label: String,
    hint: String,
    checked: Boolean,
    onCheckedChange: (Boolean) -> Unit
) {
    Row(
        Modifier
            .fillMaxWidth()
            .clip(RoundedCornerShape(16.dp))
            .clickable { onCheckedChange(!checked) }
            .padding(vertical = 6.dp),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(16.dp)
    ) {
        Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(2.dp)) {
            BasicText(label, style = IronLemonType.Button)
            BasicText(hint, style = IronLemonType.Body.copy(fontSize = 13.sp, color = IronLemonColors.TextMuted))
        }
        Box(
            Modifier
                .size(width = 52.dp, height = 30.dp)
                .clip(CircleShape)
                .background(if (checked) IronLemonColors.Lemon else IronLemonColors.SurfaceRaised)
                .border(1.dp, if (checked) IronLemonColors.Lemon else IronLemonColors.Outline, CircleShape)
                .padding(3.dp),
            contentAlignment = if (checked) Alignment.CenterEnd else Alignment.CenterStart
        ) {
            Box(
                Modifier
                    .size(24.dp)
                    .clip(CircleShape)
                    .background(if (checked) IronLemonColors.OnLemon else IronLemonColors.TextMuted)
            )
        }
    }
}

/** 2 to 8 players as round chips; the selected one in the accent colour. */
@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun PlayerCountPicker(selected: Int, onSelect: (Int) -> Unit) {
    FlowRow(horizontalArrangement = Arrangement.spacedBy(10.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
        for (n in 2..8) {
            val chosen = n == selected
            Box(
                Modifier
                    .size(48.dp)
                    .clip(CircleShape)
                    .background(if (chosen) IronLemonColors.Lemon else IronLemonColors.SurfaceRaised)
                    .border(1.dp, if (chosen) IronLemonColors.Lemon else IronLemonColors.Outline, CircleShape)
                    .clickable { onSelect(n) },
                contentAlignment = Alignment.Center
            ) {
                BasicText(
                    n.toString(),
                    style = IronLemonType.Button.copy(
                        color = if (chosen) IronLemonColors.OnLemon else IronLemonColors.Text
                    )
                )
            }
        }
    }
}
