// SPDX-FileCopyrightText: Copyright 2026 Iron Lemon Project
// SPDX-License-Identifier: GPL-2.0-or-later

package dev.ironlemon.ironlemon_emulator.ui.modern

import android.content.Context
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.BasicText
import androidx.compose.foundation.verticalScroll
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.rotate
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import dev.ironlemon.ironlemon_emulator.R
import dev.ironlemon.ironlemon_emulator.features.settings.model.StringSetting
import dev.ironlemon.ironlemon_emulator.utils.EffectEntry
import dev.ironlemon.ironlemon_emulator.utils.PostChain
import dev.ironlemon.ironlemon_emulator.utils.PostEffect
import dev.ironlemon.ironlemon_emulator.utils.PostPreset

/** Most effects the renderer runs (post_effects.cpp). */
private const val MAX_EFFECTS = 16

/**
 * The post-processing effects of [chain]: a preset to start from, then each effect in the order
 * it is drawn (tap one to tune, move, turn off or remove it) and the ones that can be added.
 * [onChange] gets the new chain after every change.
 */
@Composable
fun PostEffectsEditor(chain: String, onChange: (String) -> Unit) {
    val context = LocalContext.current
    val entries = remember(chain) { PostChain.decode(chain) }
    val preset = remember(chain) { PostPreset.of(chain) }
    var open by remember { mutableIntStateOf(-1) }
    var adding by remember { mutableStateOf(false) }
    val update: (List<EffectEntry>) -> Unit = { onChange(PostChain.encode(it)) }

    Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
        ChipGrid(PostPreset.entries.map { it.title(context) }, preset?.ordinal ?: -1) { index ->
            open = -1
            onChange(PostPreset.entries[index].chain)
        }
        BasicText(
            preset?.let { stringResource(it.descriptionRes) }
                ?: stringResource(R.string.post_pp_preset_custom),
            style = IronLemonType.Body.copy(fontSize = 13.sp)
        )
        entries.forEachIndexed { index, entry ->
            EffectCard(
                entry,
                expanded = open == index,
                onExpand = { open = if (open == index) -1 else index },
                onUpdate = { new -> update(entries.toMutableList().also { it[index] = new }) },
                onMove = { by ->
                    val target = index + by
                    if (target in entries.indices) {
                        update(entries.toMutableList().also { it.add(target, it.removeAt(index)) })
                        open = target
                    }
                },
                onRemove = {
                    open = -1
                    update(entries.filterIndexed { i, _ -> i != index })
                }
            )
        }
        if (entries.size < MAX_EFFECTS) {
            Chip(stringResource(R.string.post_pp_add), adding, Modifier.fillMaxWidth()) {
                adding = !adding
            }
        }
        if (adding && entries.size < MAX_EFFECTS) {
            ChipGrid(PostEffect.entries.map { it.title(context) }, -1) { index ->
                adding = false
                open = entries.size
                update(entries + EffectEntry(PostEffect.entries[index]))
            }
        }
    }
}

@Composable
private fun EffectCard(
    entry: EffectEntry,
    expanded: Boolean,
    onExpand: () -> Unit,
    onUpdate: (EffectEntry) -> Unit,
    onMove: (Int) -> Unit,
    onRemove: () -> Unit
) {
    val shape = RoundedCornerShape(14.dp)
    Column(
        Modifier
            .fillMaxWidth()
            .clip(shape)
            .background(IronLemonColors.SurfaceRaised)
            .border(1.dp, IronLemonColors.Outline, shape)
            .padding(8.dp),
        verticalArrangement = Arrangement.spacedBy(8.dp)
    ) {
        Chip(stringResource(entry.effect.titleRes), entry.enabled, Modifier.fillMaxWidth(), onExpand)
        if (!expanded) {
            return@Column
        }
        BasicText(
            stringResource(entry.effect.descriptionRes),
            style = IronLemonType.Body.copy(fontSize = 13.sp)
        )
        Row(
            Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.spacedBy(8.dp),
            verticalAlignment = Alignment.CenterVertically
        ) {
            Chip(
                stringResource(if (entry.enabled) R.string.post_pp_on else R.string.post_pp_preset_off),
                entry.enabled,
                Modifier.weight(1f)
            ) { onUpdate(entry.copy(enabled = !entry.enabled)) }
            IronLemonIconButton(
                R.drawable.ic_arrow_forward,
                stringResource(R.string.post_pp_move_up),
                Modifier.rotate(-90f),
                size = 38.dp
            ) { onMove(-1) }
            IronLemonIconButton(
                R.drawable.ic_arrow_forward,
                stringResource(R.string.post_pp_move_down),
                Modifier.rotate(90f),
                size = 38.dp
            ) { onMove(1) }
            IronLemonIconButton(
                R.drawable.ic_delete,
                stringResource(R.string.post_pp_remove),
                size = 38.dp
            ) { onRemove() }
        }
        entry.effect.params.forEachIndexed { index, param ->
            val value = entry.values[index]
            BasicText(
                "${stringResource(param.labelRes)}: ${param.format(value)}",
                style = IronLemonType.Body.copy(fontSize = 14.sp, color = IronLemonColors.Text)
            )
            IronLemonSlider(param.toStep(value), param.steps, { step ->
                onUpdate(
                    entry.copy(
                        values = entry.values.toMutableList().also { it[index] = param.fromStep(step) }
                    )
                )
            })
        }
    }
}

@Composable
private fun ChipGrid(names: List<String>, selected: Int, onSelect: (Int) -> Unit) {
    names.chunked(3).forEachIndexed { row, chunk ->
        Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(6.dp)) {
            chunk.forEachIndexed { column, name ->
                val index = row * 3 + column
                Chip(name, index == selected, Modifier.weight(1f)) { onSelect(index) }
            }
            repeat(3 - chunk.size) { Spacer(Modifier.weight(1f)) }
        }
    }
}

/** What a card or row of the effects shows: the preset's name, or which effects are on. */
fun postEffectsSummary(context: Context, chain: String): String =
    PostPreset.of(chain)?.title(context) ?: PostChain.summary(context, chain)

/**
 * The effects out of a game: every game's, or one game's while its settings are being edited.
 * [onChanged] runs after each change, with the setting already updated.
 */
fun showPostEffectsDialog(context: Context, needsGlobal: Boolean, onChanged: () -> Unit) {
    showIronLemonDialog(context) { dismiss ->
        var chain by remember {
            mutableStateOf(StringSetting.POST_EFFECTS.getString(needsGlobal))
        }
        var usesGlobal by remember { mutableStateOf(StringSetting.POST_EFFECTS.global) }
        IronLemonDialogCard(
            title = stringResource(R.string.post_pp_editor_title),
            buttons = {
                // A game with effects of its own can go back to every game's.
                if (!needsGlobal && !usesGlobal) {
                    IronLemonButton(
                        text = stringResource(R.string.post_pp_use_global),
                        height = 44.dp,
                        primary = false
                    ) {
                        StringSetting.POST_EFFECTS.global = true
                        usesGlobal = true
                        chain = StringSetting.POST_EFFECTS.getString(false)
                        onChanged()
                    }
                }
                IronLemonButton(
                    text = stringResource(R.string.close),
                    height = 44.dp,
                    onClick = dismiss
                )
            }
        ) {
            Column(
                Modifier
                    .heightIn(max = (LocalConfiguration.current.screenHeightDp * 0.6f).dp)
                    .verticalScroll(rememberScrollState()),
                verticalArrangement = Arrangement.spacedBy(8.dp)
            ) {
                IronLemonDialogText(stringResource(R.string.post_pp_preset_setting_desc))
                PostEffectsEditor(chain) { value ->
                    chain = value
                    StringSetting.POST_EFFECTS.setString(value)
                    usesGlobal = StringSetting.POST_EFFECTS.global
                    onChanged()
                }
            }
        }
    }
}
