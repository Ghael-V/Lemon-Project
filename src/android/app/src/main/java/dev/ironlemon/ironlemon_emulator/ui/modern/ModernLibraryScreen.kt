// SPDX-FileCopyrightText: Copyright 2026 Lemon-Project / Iron Lemon
// SPDX-License-Identifier: GPL-3.0-or-later

package dev.ironlemon.ironlemon_emulator.ui.modern

import androidx.compose.runtime.compositionLocalOf
import androidx.compose.ui.res.pluralStringResource
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.layout.defaultMinSize
import androidx.compose.foundation.shape.CircleShape
import android.content.SharedPreferences
import android.content.res.Configuration
import androidx.compose.animation.Crossfade
import androidx.compose.animation.core.animateFloatAsState
import androidx.compose.animation.core.spring
import androidx.compose.animation.core.tween
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.IntrinsicSize
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.systemBars
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.windowInsetsPadding
import androidx.compose.foundation.lazy.LazyRow
import androidx.compose.foundation.lazy.grid.GridCells
import androidx.compose.foundation.lazy.grid.GridItemSpan
import androidx.compose.foundation.lazy.grid.LazyVerticalGrid
import androidx.compose.foundation.lazy.grid.items
import androidx.compose.foundation.lazy.itemsIndexed
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.BasicText
import androidx.compose.foundation.text.BasicTextField
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.blur
import androidx.compose.ui.draw.clip
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.focus.onFocusChanged
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.ColorFilter
import androidx.compose.ui.graphics.SolidColor
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.compose.ui.zIndex
import androidx.compose.ui.window.Popup
import androidx.compose.ui.window.PopupProperties
import dev.ironlemon.ironlemon_emulator.R
import dev.ironlemon.ironlemon_emulator.model.Game
import dev.ironlemon.ironlemon_emulator.utils.GameStatsUtils

/** Lemon Online friends playing a game this library has right now; 0 shows no badge. */
val LocalFriendsPlaying = compositionLocalOf { 0 }

/** Everything the library can ask the host fragment to do. */
class LibraryActions(
    val onLaunch: (Game) -> Unit,
    val onDetails: (Game) -> Unit,
    val onToggleFavorite: (Game) -> Unit,
    val onSettings: () -> Unit,
    val onOnline: () -> Unit,
    /** Null while Iron Lemon has no statistics screen: the button is hidden. */
    val onStatistics: (() -> Unit)?,
    val onAddGames: () -> Unit,
    val onManageFolders: () -> Unit,
    val onInstallContent: () -> Unit,
    val onLaunchQLaunch: () -> Unit,
    /** Null while Iron Lemon has no performance presets: the menu entry is hidden. */
    val onPerformance: ((Game) -> Unit)?,
    val onDriverSettings: (Game) -> Unit,
    val onAddShortcut: (Game) -> Unit,
    val hasDriverOption: Boolean,
    val canPinShortcut: Boolean
)

private class SheetItem(val label: String, val selected: Boolean = false, val onClick: () -> Unit)

@Composable
fun ModernLibraryScreen(
    games: List<Game>,
    loading: Boolean,
    preferences: SharedPreferences,
    initialSelectedPath: String?,
    showQLaunch: Boolean,
    actions: LibraryActions
) {
    val context = LocalContext.current
    val landscape = LocalConfiguration.current.orientation == Configuration.ORIENTATION_LANDSCAPE

    var search by rememberSaveable { mutableStateOf("") }
    var searching by rememberSaveable { mutableStateOf(false) }
    var filterId by remember { mutableIntStateOf(GameListFilters.savedFilter(preferences)) }
    var selectedPath by rememberSaveable { mutableStateOf(initialSelectedPath) }
    var favoritesVersion by remember { mutableIntStateOf(0) }
    var sheetGame by remember { mutableStateOf<Game?>(null) }
    var showSort by remember { mutableStateOf(false) }
    var showViews by remember { mutableStateOf(false) }
    var viewMode by remember { mutableStateOf(LibraryView.fromId(preferences.getInt(LibraryView.PREF, 0))) }

    val visible = remember(games, filterId, search, favoritesVersion) {
        GameListFilters.apply(preferences, games, filterId, search)
    }
    val selected = visible.firstOrNull { it.path == selectedPath } ?: visible.firstOrNull()

    val backdrop = selected?.let { rememberGameIcon(it) }

    fun select(game: Game) {
        if (game.path == selected?.path) actions.onLaunch(game) else selectedPath = game.path
    }

    Box(Modifier.fillMaxSize().background(IronLemonColors.Background)) {
        Crossfade(targetState = backdrop, animationSpec = tween(450), label = "backdrop") { bitmap ->
            if (bitmap != null) {
                Image(
                    bitmap = bitmap,
                    contentDescription = null,
                    contentScale = ContentScale.Crop,
                    // Soft enough to hide the upscaled icon's pixels, light enough that its
                    // shapes and colours still read behind the list.
                    modifier = Modifier.fillMaxSize().blur(20.dp).graphicsLayer { alpha = 0.9f }
                )
            }
        }
        Box(
            Modifier.fillMaxSize().background(
                Brush.horizontalGradient(
                    listOf(
                        IronLemonColors.Background.copy(alpha = 0.85f),
                        IronLemonColors.Background.copy(alpha = 0.4f),
                        IronLemonColors.Background.copy(alpha = 0.1f)
                    )
                )
            )
        )
        Box(
            Modifier.fillMaxSize().background(
                Brush.verticalGradient(
                    listOf(Color.Transparent, IronLemonColors.Background.copy(alpha = 0.9f)),
                    startY = 400f
                )
            )
        )

        if (viewMode != LibraryView.CAROUSEL && landscape) {
            LandscapeBrowseLayout(
                viewMode, visible, selected, search, searching, showQLaunch, loading, actions,
                onSearch = { search = it },
                onSearching = { searching = it; if (!it) search = "" },
                onSort = { showSort = true },
                onViews = { showViews = true },
                onSelect = ::select,
                onFocusSelect = { selectedPath = it.path },
                onOpenSheet = { sheetGame = it },
                onShowAll = { search = ""; searching = false; filterId = android.view.View.NO_ID }
            )
        } else if (viewMode != LibraryView.CAROUSEL) {
            PortraitBrowseLayout(
                viewMode, visible, selected, search, searching, showQLaunch, loading, actions,
                onSearch = { search = it },
                onSearching = { searching = it; if (!it) search = "" },
                onSort = { showSort = true },
                onViews = { showViews = true },
                onSelect = ::select,
                onFocusSelect = { selectedPath = it.path },
                onOpenSheet = { sheetGame = it },
                onShowAll = { search = ""; searching = false; filterId = android.view.View.NO_ID }
            )
        } else if (landscape) {
            LandscapeLayout(
                visible, selected, search, searching, showQLaunch, loading, actions,
                onSearch = { search = it },
                onSearching = { searching = it; if (!it) search = "" },
                onSort = { showSort = true },
                onViews = { showViews = true },
                onSelect = ::select,
                onFocusSelect = { selectedPath = it.path },
                onOpenSheet = { sheetGame = it },
                onShowAll = { search = ""; searching = false; filterId = android.view.View.NO_ID }
            )
        } else {
            PortraitLayout(
                visible, selected, search, searching, showQLaunch, loading, actions,
                onSearch = { search = it },
                onSearching = { searching = it; if (!it) search = "" },
                onSort = { showSort = true },
                onViews = { showViews = true },
                onSelect = ::select,
                onFocusSelect = { selectedPath = it.path },
                onOpenSheet = { sheetGame = it },
                onShowAll = { search = ""; searching = false; filterId = android.view.View.NO_ID }
            )
        }

        sheetGame?.let { game ->
            val isFavorite = preferences.getBoolean(game.keyIsFavorite, false)
            IronLemonSheet(
                title = game.title,
                items = listOfNotNull(
                    SheetItem(stringResource(R.string.play)) { actions.onLaunch(game) },
                    SheetItem(stringResource(R.string.per_game_settings)) { actions.onDetails(game) },
                    actions.onPerformance?.let { onPerformance ->
                        SheetItem(stringResource(R.string.performance_preset)) { onPerformance(game) }
                    },
                    SheetItem(
                        stringResource(
                            if (isFavorite) R.string.remove_from_favorites else R.string.add_to_favorites
                        )
                    ) {
                        actions.onToggleFavorite(game)
                        favoritesVersion++
                    }
                ) + listOfNotNull(
                    if (actions.hasDriverOption) {
                        SheetItem(stringResource(R.string.freedreno_per_game_title)) {
                            actions.onDriverSettings(game)
                        }
                    } else {
                        null
                    },
                    if (actions.canPinShortcut) {
                        SheetItem(stringResource(R.string.add_to_home_screen)) { actions.onAddShortcut(game) }
                    } else {
                        null
                    }
                ),
                onDismiss = { sheetGame = null }
            )
        }
        if (showViews) {
            IronLemonSheet(
                title = stringResource(R.string.library_view),
                items = LibraryView.values().map { view ->
                    SheetItem(stringResource(view.label), selected = viewMode == view) {
                        viewMode = view
                        preferences.edit().putInt(LibraryView.PREF, view.id).apply()
                    }
                },
                onDismiss = { showViews = false }
            )
        }
        if (showSort) {
            IronLemonSheet(
                title = stringResource(R.string.statistics_sort_by),
                items = GameListFilters.options.map { (id, label) ->
                    SheetItem(stringResource(label), selected = filterId == id) {
                        filterId = id
                        preferences.edit().putInt(GameListFilters.PREF_SORT_TYPE, id).apply()
                    }
                },
                onDismiss = { showSort = false }
            )
        }
    }
}

@Composable
private fun LandscapeLayout(
    visible: List<Game>,
    selected: Game?,
    search: String,
    searching: Boolean,
    showQLaunch: Boolean,
    loading: Boolean,
    actions: LibraryActions,
    onSearch: (String) -> Unit,
    onSearching: (Boolean) -> Unit,
    onSort: () -> Unit,
    onViews: () -> Unit,
    onSelect: (Game) -> Unit,
    onFocusSelect: (Game) -> Unit,
    onOpenSheet: (Game) -> Unit,
    onShowAll: () -> Unit
) {
    val listState = rememberLazyListState()
    LaunchedEffect(selected?.path) {
        val index = visible.indexOfFirst { it.path == selected?.path }
        if (index >= 0) listState.animateScrollToItem(index)
    }

    Column(
        Modifier
            .fillMaxSize()
            .windowInsetsPadding(WindowInsets.systemBars)
            .padding(horizontal = 36.dp, vertical = 12.dp)
    ) {
        TopBar(search, searching, onSearch, onSearching, onSort, onViews, actions)
        Spacer(Modifier.height(10.dp))

        // The row of tiles takes whatever height is left after the title, buttons and shortcuts,
        // so the same screen fits a 1080p handheld (about 400 dp once the system bars are out) and
        // a tablet alike.
        BoxWithConstraints(Modifier.weight(1f).fillMaxWidth()) {
            if (visible.isEmpty()) {
                EmptyState(actions, loading)
            } else {
                val rowHeight = (maxHeight - 100.dp).coerceIn(112.dp, 214.dp)
                val selectedSize = rowHeight - 14.dp
                // Every tile takes the same slot; the selected one is only drawn bigger. That keeps
                // the scroll maths exact, so the selected tile always lands in the middle.
                val slot = selectedSize * 0.76f
                val selectedScale = selectedSize / slot
                // Never negative: a window narrower than one tile (split screen, a resize) made
                // Compose throw "Start padding must be non-negative" and close the app.
                val sidePadding = ((maxWidth - slot) / 2).coerceAtLeast(0.dp)
                Column(horizontalAlignment = Alignment.CenterHorizontally) {
                    LazyRow(
                        state = listState,
                        contentPadding = PaddingValues(horizontal = sidePadding, vertical = 6.dp),
                        horizontalArrangement = Arrangement.spacedBy(30.dp),
                        verticalAlignment = Alignment.CenterVertically,
                        modifier = Modifier.fillMaxWidth().height(rowHeight)
                    ) {
                        itemsIndexed(visible, key = { _, game -> game.path }) { _, game ->
                            val isSelected = game.path == selected?.path
                            val scale by animateFloatAsState(
                                targetValue = if (isSelected) selectedScale else 1f,
                                animationSpec = spring(dampingRatio = 0.7f, stiffness = 300f),
                                label = "tileScale"
                            )
                            Box(
                                Modifier
                                    .size(slot)
                                    .zIndex(if (isSelected) 1f else 0f)
                                    .graphicsLayer {
                                        scaleX = scale
                                        scaleY = scale
                                    }
                            ) {
                                GameTile(
                                    game = game,
                                    size = slot,
                                    selected = isSelected,
                                    dimmed = !isSelected,
                                    modifier = Modifier.onFocusChanged { if (it.hasFocus) onFocusSelect(game) },
                                    onLongClick = { onOpenSheet(game) },
                                    onClick = { onSelect(game) }
                                )
                            }
                        }
                    }
                    selected?.let { HeroInfo(it, actions, centered = true, onMore = { onOpenSheet(it) }) }
                }
            }
        }

        Spacer(Modifier.height(8.dp))
        ShortcutRow(actions, showQLaunch, onShowAll, tileHeight = 64.dp)
    }
}

@Composable
private fun PortraitLayout(
    visible: List<Game>,
    selected: Game?,
    search: String,
    searching: Boolean,
    showQLaunch: Boolean,
    loading: Boolean,
    actions: LibraryActions,
    onSearch: (String) -> Unit,
    onSearching: (Boolean) -> Unit,
    onSort: () -> Unit,
    onViews: () -> Unit,
    onSelect: (Game) -> Unit,
    onFocusSelect: (Game) -> Unit,
    onOpenSheet: (Game) -> Unit,
    onShowAll: () -> Unit
) {
    Column(
        Modifier
            .fillMaxSize()
            .windowInsetsPadding(WindowInsets.systemBars)
            .padding(horizontal = 18.dp, vertical = 8.dp)
    ) {
        TopBar(search, searching, onSearch, onSearching, onSort, onViews, actions)
        Spacer(Modifier.height(12.dp))
        if (visible.isEmpty()) {
            EmptyState(actions, loading)
            return@Column
        }
        LazyVerticalGrid(
            columns = GridCells.Fixed(2),
            horizontalArrangement = Arrangement.spacedBy(14.dp),
            verticalArrangement = Arrangement.spacedBy(14.dp),
            contentPadding = PaddingValues(bottom = 24.dp),
            modifier = Modifier.fillMaxSize()
        ) {
            selected?.let {
                item(span = { GridItemSpan(2) }) { HeroInfo(it, actions, onMore = { onOpenSheet(it) }) }
            }
            items(visible, key = { it.path }) { game ->
                GameTile(
                    game = game,
                    size = 160.dp,
                    selected = game.path == selected?.path,
                    dimmed = game.path != selected?.path,
                    modifier = Modifier.fillMaxWidth().onFocusChanged { if (it.hasFocus) onFocusSelect(game) },
                    onLongClick = { onOpenSheet(game) },
                    onClick = { onSelect(game) }
                )
            }
            item(span = { GridItemSpan(2) }) {
                ShortcutRow(actions, showQLaunch, onShowAll, tileHeight = 84.dp)
            }
        }
    }
}

@Composable
internal fun TopBar(
    search: String,
    searching: Boolean,
    onSearch: (String) -> Unit,
    onSearching: (Boolean) -> Unit,
    onSort: () -> Unit,
    onViews: () -> Unit,
    actions: LibraryActions
) {
    val logo = @Composable {
        Image(
            painter = painterResource(R.drawable.ic_yuzu),
            contentDescription = null,
            modifier = Modifier.size(56.dp)
        )
    }
    val title = @Composable { modifier: Modifier ->
        BasicText(
            text = stringResource(R.string.lemon_library),
            style = IronLemonType.Display,
            maxLines = 1,
            overflow = TextOverflow.Ellipsis,
            modifier = modifier.padding(start = 4.dp)
        )
    }
    val buttons = @Composable {
        IronLemonIconButton(R.drawable.ic_search, stringResource(R.string.home_search_games)) {
            onSearching(true)
        }
        IronLemonIconButton(R.drawable.ic_view_grid, stringResource(R.string.library_view), onClick = onViews)
        IronLemonIconButton(R.drawable.ic_filter, stringResource(R.string.statistics_sort_by), onClick = onSort)
        actions.onStatistics?.let { onStatistics ->
            IronLemonIconButton(R.drawable.ic_bar_chart, stringResource(R.string.statistics), onClick = onStatistics)
        }
        OnlineButton(LocalFriendsPlaying.current, actions.onOnline)
        IronLemonIconButton(R.drawable.ic_settings, stringResource(R.string.preferences_settings), onClick = actions.onSettings)
    }
    val searchBar = @Composable { modifier: Modifier ->
        SearchField(search, onSearch, modifier)
        IronLemonIconButton(R.drawable.ic_clear, stringResource(android.R.string.cancel)) {
            onSearching(false)
        }
    }

    BoxWithConstraints(Modifier.fillMaxWidth()) {
        if (maxWidth < 600.dp) {
            // Phones in portrait: the title gets its own line, the buttons go underneath.
            Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                Row(Modifier.fillMaxWidth().height(48.dp), verticalAlignment = Alignment.CenterVertically) {
                    logo()
                    title(Modifier.weight(1f))
                }
                Row(
                    Modifier.fillMaxWidth().height(48.dp),
                    horizontalArrangement = if (searching) Arrangement.Start else Arrangement.SpaceBetween,
                    verticalAlignment = Alignment.CenterVertically
                ) {
                    if (searching) {
                        searchBar(Modifier.weight(1f).padding(end = 8.dp))
                    } else {
                        buttons()
                    }
                }
            }
        } else {
            Row(Modifier.fillMaxWidth().height(48.dp), verticalAlignment = Alignment.CenterVertically) {
                logo()
                if (searching) {
                    searchBar(Modifier.weight(1f).padding(horizontal = 8.dp))
                } else {
                    title(Modifier.weight(1f))
                    Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) { buttons() }
                }
            }
        }
    }
}

@Composable
private fun SearchField(value: String, onValueChange: (String) -> Unit, modifier: Modifier) {
    val focusRequester = remember { FocusRequester() }
    LaunchedEffect(Unit) { runCatching { focusRequester.requestFocus() } }
    val shape = RoundedCornerShape(24.dp)
    Row(
        modifier
            .height(44.dp)
            .clip(shape)
            .background(IronLemonColors.SurfaceRaised.copy(alpha = 0.8f))
            .border(1.dp, IronLemonColors.gradient(0.6f), shape)
            .padding(horizontal = 16.dp),
        verticalAlignment = Alignment.CenterVertically
    ) {
        Image(
            painter = painterResource(R.drawable.ic_search),
            contentDescription = null,
            colorFilter = ColorFilter.tint(IronLemonColors.TextMuted),
            modifier = Modifier.size(18.dp)
        )
        Spacer(Modifier.width(10.dp))
        BasicTextField(
            value = value,
            onValueChange = onValueChange,
            singleLine = true,
            textStyle = IronLemonType.Button.copy(fontSize = 15.sp),
            cursorBrush = SolidColor(IronLemonColors.Lemon),
            modifier = Modifier.weight(1f).focusRequester(focusRequester),
            decorationBox = { inner ->
                Box(contentAlignment = Alignment.CenterStart) {
                    if (value.isEmpty()) {
                        BasicText(stringResource(R.string.home_search_games), style = IronLemonType.Body)
                    }
                    inner()
                }
            }
        )
    }
}

@Composable
internal fun HeroInfo(game: Game, actions: LibraryActions, centered: Boolean = false, onMore: () -> Unit) {
    val context = LocalContext.current
    val playtime = remember(game.path) { GameStatsUtils.buildAbbreviated(context, game) }
    val arrangement = if (centered) Arrangement.spacedBy(12.dp, Alignment.CenterHorizontally) else Arrangement.spacedBy(12.dp)
    Column(
        Modifier.fillMaxWidth().padding(top = 6.dp),
        verticalArrangement = Arrangement.spacedBy(12.dp),
        horizontalAlignment = if (centered) Alignment.CenterHorizontally else Alignment.Start
    ) {
        Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = arrangement) {
            BasicText(
                text = game.title,
                style = IronLemonType.Display,
                maxLines = 1,
                modifier = Modifier.weight(1f, fill = false)
            )
            if (playtime != null) {
                BasicText(
                    text = playtime,
                    style = IronLemonType.Body,
                    modifier = Modifier
                        .clip(RoundedCornerShape(10.dp))
                        .background(IronLemonColors.Background.copy(alpha = 0.55f))
                        .padding(horizontal = 12.dp, vertical = 6.dp)
                )
            }
        }
        Row(horizontalArrangement = arrangement, verticalAlignment = Alignment.CenterVertically) {
            IronLemonButton(
                text = stringResource(R.string.play),
                iconRes = R.drawable.ic_play,
                primary = true,
                height = 46.dp,
                modifier = Modifier.width(180.dp)
            ) { actions.onLaunch(game) }
            IronLemonButton(text = stringResource(R.string.lemon_view_details), height = 46.dp) {
                actions.onDetails(game)
            }
            IronLemonIconButton(
                R.drawable.ic_more_vert,
                stringResource(R.string.lemon_more_options),
                size = 46.dp,
                onClick = onMore
            )
        }
    }
}

@Composable
internal fun ShortcutRow(actions: LibraryActions, showQLaunch: Boolean, onShowAll: () -> Unit, tileHeight: Dp) {
    // At least tileHeight, all as tall as the tallest: with a large system font the icon and label
    // need more. The labels share one size, the largest at which all of them fit.
    val labelFit = remember { LabelFit() }
    Row(
        Modifier.fillMaxWidth().height(IntrinsicSize.Min),
        horizontalArrangement = Arrangement.spacedBy(14.dp)
    ) {
        val modifier = Modifier.weight(1f).fillMaxHeight().heightIn(min = tileHeight)
        ShortcutTile(R.drawable.ic_home, stringResource(R.string.lemon_all_games), modifier, labelFit, onShowAll)
        ShortcutTile(R.drawable.ic_folder_open, stringResource(R.string.lemon_game_folders), modifier, labelFit, actions.onManageFolders)
        ShortcutTile(R.drawable.ic_install, stringResource(R.string.lemon_manage_data), modifier, labelFit, actions.onInstallContent)
        ShortcutTile(R.drawable.ic_add, stringResource(R.string.add_games), modifier, labelFit, actions.onAddGames)
        if (showQLaunch) {
            ShortcutTile(R.drawable.ic_controller, stringResource(R.string.qlaunch_applet), modifier, labelFit, actions.onLaunchQLaunch)
        }
    }
}

@Composable
internal fun EmptyState(actions: LibraryActions, loading: Boolean) {
    if (loading) {
        Box(Modifier.fillMaxSize())
        return
    }
    Column(
        Modifier.fillMaxSize().padding(24.dp),
        verticalArrangement = Arrangement.Center,
        horizontalAlignment = Alignment.CenterHorizontally
    ) {
        BasicText(
            text = stringResource(R.string.empty_gamelist),
            style = IronLemonType.Body.copy(fontSize = 16.sp)
        )
        Spacer(Modifier.height(18.dp))
        IronLemonButton(
            text = stringResource(R.string.add_games),
            iconRes = R.drawable.ic_add,
            primary = true,
            onClick = actions.onAddGames
        )
    }
}

/** A centered card of choices, used for a game's options and for sorting. */
@Composable
private fun IronLemonSheet(title: String, items: List<SheetItem>, onDismiss: () -> Unit) {
    val first = remember { FocusRequester() }
    LaunchedEffect(Unit) { runCatching { first.requestFocus() } }
    Popup(
        alignment = Alignment.Center,
        onDismissRequest = onDismiss,
        properties = PopupProperties(focusable = true)
    ) {
        val shape = RoundedCornerShape(26.dp)
        Column(
            Modifier
                .width(340.dp)
                .clip(shape)
                .background(IronLemonColors.Surface)
                .border(1.dp, IronLemonColors.Outline, shape)
                .padding(18.dp),
            verticalArrangement = Arrangement.spacedBy(8.dp)
        ) {
            BasicText(title, style = IronLemonType.Heading, maxLines = 2, modifier = Modifier.padding(bottom = 6.dp))
            items.forEachIndexed { index, item ->
                val itemShape = RoundedCornerShape(16.dp)
                Row(
                    Modifier
                        .fillMaxWidth()
                        .height(50.dp)
                        .then(if (index == 0) Modifier.focusRequester(first) else Modifier)
                        .lemonInteractive(
                            shape = itemShape,
                            cornerRadius = 16.dp,
                            selected = item.selected,
                            focusScale = 1.03f,
                            glowColor = IronLemonColors.Orange,
                            onClick = { item.onClick(); onDismiss() }
                        )
                        .clip(itemShape)
                        .background(IronLemonColors.SurfaceRaised)
                        .padding(horizontal = 18.dp),
                    verticalAlignment = Alignment.CenterVertically
                ) {
                    BasicText(item.label, style = IronLemonType.Button)
                }
            }
        }
    }
}

/** The Online button, with a badge counting the friends you could join. */
@Composable
private fun OnlineButton(friendsPlaying: Int, onClick: () -> Unit) {
    val title = stringResource(R.string.online_title)
    val label = if (friendsPlaying <= 0) {
        title
    } else {
        "$title. " + pluralStringResource(R.plurals.online_friends_playing, friendsPlaying, friendsPlaying)
    }
    Box {
        IronLemonIconButton(R.drawable.ic_multiplayer, label, onClick = onClick)
        if (friendsPlaying > 0) {
            Box(
                modifier = Modifier
                    .align(Alignment.TopEnd)
                    .offset(x = 4.dp, y = (-4).dp)
                    .defaultMinSize(minWidth = 18.dp, minHeight = 18.dp)
                    .clip(CircleShape)
                    .background(IronLemonColors.Lemon)
                    .padding(horizontal = 4.dp),
                contentAlignment = Alignment.Center
            ) {
                BasicText(
                    text = friendsPlaying.coerceAtMost(9).toString() + if (friendsPlaying > 9) "+" else "",
                    style = IronLemonType.Label.copy(color = IronLemonColors.OnLemon)
                )
            }
        }
    }
}
