// SPDX-FileCopyrightText: Copyright 2026 Iron Lemon
// SPDX-License-Identifier: GPL-2.0-or-later

package dev.ironlemon.ironlemon_emulator.fragments

import android.os.Bundle
import android.view.LayoutInflater
import android.view.View
import android.view.ViewGroup
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.imePadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.BasicText
import androidx.compose.foundation.verticalScroll
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.platform.ComposeView
import androidx.compose.ui.platform.ViewCompositionStrategy
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.fragment.app.Fragment
import androidx.fragment.app.activityViewModels
import androidx.navigation.findNavController
import androidx.navigation.fragment.navArgs
import com.google.android.material.transition.MaterialSharedAxis
import dev.ironlemon.ironlemon_emulator.R
import dev.ironlemon.ironlemon_emulator.model.Game
import dev.ironlemon.ironlemon_emulator.model.HomeViewModel
import dev.ironlemon.ironlemon_emulator.ui.modern.IronLemonButton
import dev.ironlemon.ironlemon_emulator.ui.modern.IronLemonColors
import dev.ironlemon.ironlemon_emulator.ui.modern.IronLemonIconButton
import dev.ironlemon.ironlemon_emulator.ui.modern.IronLemonPage
import dev.ironlemon.ironlemon_emulator.ui.modern.IronLemonTextField
import dev.ironlemon.ironlemon_emulator.ui.modern.IronLemonType
import dev.ironlemon.ironlemon_emulator.utils.DriverEnvironment

/**
 * The GPU driver's environment variables: the global list, or a game's own list when opened for
 * a game (from its driver manager or the library). Every change is saved at once.
 */
class DriverEnvironmentFragment : Fragment() {
    private val homeViewModel: HomeViewModel by activityViewModels()

    private val args by navArgs<DriverEnvironmentFragmentArgs>()

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        enterTransition = MaterialSharedAxis(MaterialSharedAxis.X, true)
        returnTransition = MaterialSharedAxis(MaterialSharedAxis.X, false)
    }

    override fun onCreateView(
        inflater: LayoutInflater,
        container: ViewGroup?,
        savedInstanceState: Bundle?
    ): View = ComposeView(requireContext()).apply {
        setViewCompositionStrategy(ViewCompositionStrategy.DisposeOnViewTreeLifecycleDestroyed)
        setContent {
            DriverEnvironmentScreen(
                game = args.game,
                onBack = { findNavController().popBackStack() }
            )
        }
    }

    override fun onViewCreated(view: View, savedInstanceState: Bundle?) {
        super.onViewCreated(view, savedInstanceState)
        homeViewModel.setNavigationVisibility(visible = false, animated = true)
        homeViewModel.setStatusBarShadeVisibility(visible = false)
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun DriverEnvironmentScreen(game: Game?, onBack: () -> Unit) {
    var vars by remember { mutableStateOf(DriverEnvironment.read(game)) }
    var name by remember { mutableStateOf("") }
    var value by remember { mutableStateOf("") }
    var nameError by remember { mutableStateOf(false) }
    val presets = remember {
        if (DriverEnvironment.isMali()) DriverEnvironment.panvkPresets else DriverEnvironment.turnipPresets
    }

    fun update(newVars: Map<String, String>) {
        vars = newVars.toSortedMap()
        DriverEnvironment.write(game, vars)
    }

    IronLemonPage(title = stringResource(R.string.driver_env_title), onBack = onBack) {
        Column(
            Modifier
                .fillMaxSize()
                // Room for the keyboard, so the name and value fields scroll above it.
                .imePadding()
                .verticalScroll(rememberScrollState())
                .padding(horizontal = 24.dp, vertical = 8.dp),
            verticalArrangement = Arrangement.spacedBy(12.dp)
        ) {
            if (game != null) {
                BasicText(game.title, style = IronLemonType.Heading)
                BasicText(stringResource(R.string.driver_env_per_game_note), style = IronLemonType.Body)
            }

            BasicText(stringResource(R.string.driver_env_presets), style = IronLemonType.Label)
            FlowRow(
                horizontalArrangement = Arrangement.spacedBy(12.dp),
                verticalArrangement = Arrangement.spacedBy(12.dp)
            ) {
                presets.forEach { preset ->
                    IronLemonButton(
                        text = "${preset.name}=${preset.flag}",
                        height = 44.dp,
                        onClick = { update(DriverEnvironment.withPreset(vars, preset)) }
                    )
                }
            }

            BasicText(stringResource(R.string.driver_env_variables), style = IronLemonType.Label)
            if (vars.isEmpty()) {
                BasicText(stringResource(R.string.driver_env_none), style = IronLemonType.Body)
            }
            vars.forEach { (varName, varValue) ->
                VariableRow(varName, varValue) { update(vars - varName) }
            }

            BasicText(stringResource(R.string.driver_env_add_title), style = IronLemonType.Label)
            Row(verticalAlignment = Alignment.Bottom) {
                Column(Modifier.weight(1f)) {
                    BasicText(stringResource(R.string.driver_env_name), style = IronLemonType.Body)
                    Spacer(Modifier.height(4.dp))
                    IronLemonTextField(name, { name = it.trim(); nameError = false })
                }
                Spacer(Modifier.width(12.dp))
                Column(Modifier.weight(1f)) {
                    BasicText(stringResource(R.string.driver_env_value), style = IronLemonType.Body)
                    Spacer(Modifier.height(4.dp))
                    IronLemonTextField(value, { value = it })
                }
                Spacer(Modifier.width(12.dp))
                IronLemonButton(
                    text = stringResource(R.string.driver_env_add),
                    iconRes = R.drawable.ic_add,
                    primary = true,
                    onClick = {
                        if (DriverEnvironment.isValidName(name)) {
                            update(vars + (name to value.trim()))
                            name = ""
                            value = ""
                        } else {
                            nameError = true
                        }
                    }
                )
            }
            if (nameError) {
                BasicText(
                    stringResource(R.string.driver_env_invalid_name),
                    style = IronLemonType.Body.copy(color = IronLemonColors.Red)
                )
            }

            Spacer(Modifier.height(8.dp))
            BasicText(stringResource(R.string.driver_env_info), style = IronLemonType.Body)
            Spacer(Modifier.height(24.dp))
        }
    }
}

@Composable
private fun VariableRow(name: String, value: String, onDelete: () -> Unit) {
    val shape = RoundedCornerShape(20.dp)
    Row(
        Modifier
            .fillMaxWidth()
            .clip(shape)
            .background(IronLemonColors.Surface)
            .border(1.dp, IronLemonColors.Outline, shape)
            .padding(horizontal = 20.dp, vertical = 12.dp),
        verticalAlignment = Alignment.CenterVertically
    ) {
        Column(Modifier.weight(1f)) {
            BasicText(name, style = IronLemonType.Heading, maxLines = 1, overflow = TextOverflow.Ellipsis)
            BasicText(
                value.ifEmpty { " " },
                style = IronLemonType.Body.copy(color = IronLemonColors.Text),
                maxLines = 2,
                overflow = TextOverflow.Ellipsis
            )
        }
        IronLemonIconButton(
            iconRes = R.drawable.ic_delete,
            description = stringResource(R.string.delete),
            onClick = onDelete
        )
    }
}
