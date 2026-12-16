// SPDX-FileCopyrightText: Copyright 2026 Lemon-Project
// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

package dev.lemon.lemon_emu.fragments

import android.Manifest
import android.content.Intent
import android.os.Build
import android.os.Bundle
import android.view.LayoutInflater
import android.view.View
import android.view.ViewGroup
import androidx.activity.OnBackPressedCallback
import androidx.activity.result.contract.ActivityResultContracts
import androidx.annotation.RequiresApi
import androidx.appcompat.app.AppCompatActivity
import androidx.core.app.NotificationManagerCompat
import androidx.core.content.ContextCompat
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.platform.ComposeView
import androidx.compose.ui.platform.ViewCompositionStrategy
import androidx.core.view.ViewCompat
import androidx.core.view.WindowInsetsCompat
import androidx.core.view.isVisible
import androidx.core.view.updatePadding
import androidx.fragment.app.Fragment
import androidx.fragment.app.activityViewModels
import androidx.navigation.findNavController
import androidx.preference.PreferenceManager
import androidx.viewpager2.widget.ViewPager2.OnPageChangeCallback
import com.google.android.material.transition.MaterialFadeThrough
import dev.lemon.lemon_emu.NativeLibrary
import java.io.File
import dev.lemon.lemon_emu.R
import dev.lemon.lemon_emu.LemonApplication
import dev.lemon.lemon_emu.adapters.SetupAdapter
import dev.lemon.lemon_emu.databinding.FragmentSetupBinding
import dev.lemon.lemon_emu.features.settings.model.Settings
import dev.lemon.lemon_emu.model.ButtonState
import dev.lemon.lemon_emu.model.GamesViewModel
import dev.lemon.lemon_emu.model.HomeViewModel
import dev.lemon.lemon_emu.model.PageButton
import dev.lemon.lemon_emu.model.SetupCallback
import dev.lemon.lemon_emu.model.SetupPage
import dev.lemon.lemon_emu.model.PageState
import dev.lemon.lemon_emu.ui.main.MainActivity
import dev.lemon.lemon_emu.utils.DirectoryInitialization
import dev.lemon.lemon_emu.utils.EmulatorMigration
import androidx.compose.ui.graphics.toArgb
import dev.lemon.lemon_emu.ui.modern.LemonColors
import dev.lemon.lemon_emu.ui.modern.ModernWelcomeScreen
import dev.lemon.lemon_emu.ui.modern.UiMode
import dev.lemon.lemon_emu.utils.LosslessScalingHelper
import dev.lemon.lemon_emu.utils.NativeConfig
import dev.lemon.lemon_emu.utils.ViewUtils
import dev.lemon.lemon_emu.utils.ViewUtils.setVisible
import dev.lemon.lemon_emu.utils.collect

class SetupFragment : Fragment() {
    private var _binding: FragmentSetupBinding? = null
    private val binding get() = _binding!!

    private val homeViewModel: HomeViewModel by activityViewModels()
    private val gamesViewModel: GamesViewModel by activityViewModels()

    private lateinit var mainActivity: MainActivity

    private lateinit var hasBeenWarned: BooleanArray

    private lateinit var pages: MutableList<SetupPage>

    private lateinit var pageButtonCallback: SetupCallback

    companion object {
        const val KEY_NEXT_VISIBILITY = "NextButtonVisibility"
        const val KEY_BACK_VISIBILITY = "BackButtonVisibility"
        const val KEY_HAS_BEEN_WARNED = "HasBeenWarned"
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        exitTransition = MaterialFadeThrough()
    }

    override fun onCreateView(
        inflater: LayoutInflater,
        container: ViewGroup?,
        savedInstanceState: Bundle?
    ): View {
        _binding = FragmentSetupBinding.inflate(layoutInflater)
        return binding.root
    }

    override fun onViewCreated(view: View, savedInstanceState: Bundle?) {
        mainActivity = requireActivity() as MainActivity

        requireActivity().onBackPressedDispatcher.addCallback(
            viewLifecycleOwner,
            object : OnBackPressedCallback(true) {
                override fun handleOnBackPressed() {
                    if (binding.viewPager2.currentItem > 0) {
                        pageBackward()
                    } else {
                        requireActivity().finish()
                    }
                }
            }
        )

        requireActivity().window.navigationBarColor =
            ContextCompat.getColor(requireContext(), android.R.color.transparent)

        showModernWelcome()

        pages = mutableListOf<SetupPage>()
        pages.apply {
            add(
                SetupPage(
                    R.drawable.ic_permission,
                    R.string.permissions,
                    R.string.permissions_description,
                    mutableListOf<PageButton>().apply {
                        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
                            add(
                                PageButton(
                                    R.drawable.ic_notification,
                                    R.string.notifications,
                                    R.string.notifications_description,
                                    {
                                        pageButtonCallback = it
                                        permissionLauncher.launch(
                                            Manifest.permission.POST_NOTIFICATIONS
                                        )
                                    },
                                    {
                                        if (NotificationManagerCompat.from(requireContext())
                                                .areNotificationsEnabled()
                                        ) {
                                            ButtonState.BUTTON_ACTION_COMPLETE
                                        } else {
                                            ButtonState.BUTTON_ACTION_INCOMPLETE
                                        }
                                    },
                                    false,
                                    false,
                                )
                            )
                        }
                    },
                    {
                        if (NotificationManagerCompat.from(requireContext())
                                .areNotificationsEnabled()
                        ) {
                            PageState.COMPLETE
                        } else {
                            PageState.INCOMPLETE
                        }
                    }
                )
            )
            add(
                SetupPage(
                    R.drawable.ic_folder_open,
                    R.string.emulator_data,
                    R.string.emulator_data_description,
                    mutableListOf<PageButton>().apply {
                        // Coming from Eden/Citron/yuzu: one step brings saves, keys and firmware
                        // over, so it goes first. Only shown when such an emulator is installed.
                        if (EmulatorMigration.findSources(requireContext()).isNotEmpty()) {
                            add(
                                PageButton(
                                    R.drawable.ic_import,
                                    R.string.migrate_from_emulator,
                                    R.string.migrate_from_emulator_setup_description,
                                    {
                                        pageButtonCallback = it
                                        emulatorMigration.start()
                                    },
                                    {
                                        if (migrationDone) {
                                            ButtonState.BUTTON_ACTION_COMPLETE
                                        } else {
                                            ButtonState.BUTTON_ACTION_INCOMPLETE
                                        }
                                    }
                                )
                            )
                        }
                        add(
                            PageButton(
                                R.drawable.ic_key,
                                R.string.keys,
                                R.string.keys_description,
                                {
                                    pageButtonCallback = it
                                    getProdKey.launch(arrayOf("*/*"))
                                },
                                {
                                    val file = File(
                                        DirectoryInitialization.userDirectory + "/keys/prod.keys"
                                    )
                                    if (file.exists() && NativeLibrary.areKeysPresent()) {
                                        ButtonState.BUTTON_ACTION_COMPLETE
                                    } else {
                                        ButtonState.BUTTON_ACTION_INCOMPLETE
                                    }
                                },
                                false,
                                true,
                                R.string.install_prod_keys_warning,
                                R.string.install_prod_keys_warning_description,
                                R.string.install_prod_keys_warning_help,
                            )
                        )
                        add(
                            PageButton(
                                R.drawable.ic_firmware,
                                R.string.firmware,
                                R.string.firmware_description,
                                {
                                    pageButtonCallback = it
                                    getFirmware.launch(arrayOf("application/zip"))
                                },
                                {
                                    if (NativeLibrary.isFirmwareAvailable()) {
                                        ButtonState.BUTTON_ACTION_COMPLETE
                                    } else {
                                        ButtonState.BUTTON_ACTION_INCOMPLETE
                                    }
                                },
                                false,
                                true,
                                R.string.install_firmware_warning,
                                R.string.install_firmware_warning_description,
                                R.string.install_firmware_warning_help,
                            )
                        )
                        add(
                            PageButton(
                                R.drawable.ic_duck,
                                R.string.lossless_scaling,
                                R.string.lossless_scaling_setup_description,
                                {
                                    // Lemon FG is built in: Lossless.dll is only for whoever
                                    // prefers Lossless Scaling and owns a copy.
                                    val callback = it
                                    MessageDialogFragment.newInstance(
                                        activity = requireActivity(),
                                        titleId = R.string.lemon_fg_included,
                                        descriptionId = R.string.lemon_fg_included_description,
                                        positiveButtonTitleId = R.string.lemon_fg_use,
                                        showNegativeButton = true,
                                        negativeButtonTitleId = R.string.lossless_scaling_load_anyway,
                                        negativeAction = {
                                            pageButtonCallback = callback
                                            getLosslessDll.launch(arrayOf("*/*"))
                                        }
                                    ).show(childFragmentManager, MessageDialogFragment.TAG)
                                },
                                {
                                    if (LosslessScalingHelper.isInstalled()) {
                                        ButtonState.BUTTON_ACTION_COMPLETE
                                    } else {
                                        ButtonState.BUTTON_ACTION_INCOMPLETE
                                    }
                                }
                            )
                        )
                        // No driver step: supported GPUs get the bundled Lemon-Ade driver
                        // automatically (see BundledDriver), and the driver manager stays in
                        // Settings for anyone who wants another one.
                        add(
                            PageButton(
                                R.drawable.ic_controller,
                                R.string.games,
                                R.string.games_description,
                                {
                                    pageButtonCallback = it
                                    getGamesDirectory.launch(Intent(Intent.ACTION_OPEN_DOCUMENT_TREE).data)
                                },
                                {
                                    if (NativeConfig.getGameDirs().isNotEmpty()) {
                                        ButtonState.BUTTON_ACTION_COMPLETE
                                    } else {
                                        ButtonState.BUTTON_ACTION_INCOMPLETE
                                    }
                                },
                                false,
                                true,
                                R.string.add_games_warning,
                                R.string.add_games_warning_description,
                                R.string.add_games_warning_help,
                            )
                        )
                    },
                    {
                        val file = File(
                            DirectoryInitialization.userDirectory + "/keys/prod.keys"
                        )
                        if (file.exists() && NativeLibrary.areKeysPresent() &&
                            NativeLibrary.isFirmwareAvailable() && NativeConfig.getGameDirs()
                                .isNotEmpty()
                        ) {
                            PageState.COMPLETE
                        } else {
                            PageState.INCOMPLETE
                        }
                    }
                )
            )
            add(
                SetupPage(
                    R.drawable.ic_check,
                    R.string.done,
                    R.string.done_description,
                    mutableListOf<PageButton>().apply {
                        add(
                            PageButton(
                                R.drawable.ic_arrow_forward,
                                R.string.get_started,
                                0,
                                buttonAction = {
                                    finishSetup()
                                },
                                buttonState = {
                                    ButtonState.BUTTON_ACTION_UNDEFINED
                                },
                            )
                        )
                    }
                ) { PageState.UNDEFINED }
            )
        }

        homeViewModel.shouldPageForward.collect(
            viewLifecycleOwner,
            resetState = { homeViewModel.setShouldPageForward(false) }
        ) { if (it) pageForward() }
        homeViewModel.gamesDirSelected.collect(
            viewLifecycleOwner,
            resetState = { homeViewModel.setGamesDirSelected(false) }
        ) { if (it) checkForButtonState.invoke() }

        binding.viewPager2.apply {
            adapter = SetupAdapter(requireActivity() as AppCompatActivity, pages)
            offscreenPageLimit = 2
            isUserInputEnabled = false
        }

        binding.viewPager2.registerOnPageChangeCallback(object : OnPageChangeCallback() {
            var previousPosition: Int = 0

            override fun onPageSelected(position: Int) {
                super.onPageSelected(position)

                val isFirstPage = position == 0
                val isLastPage = position == pages.size - 1

                if (isFirstPage) {
                    ViewUtils.hideView(binding.buttonBack)
                } else {
                    ViewUtils.showView(binding.buttonBack)
                }

                if (isLastPage) {
                    ViewUtils.hideView(binding.buttonNext)
                } else {
                    ViewUtils.showView(binding.buttonNext)
                }

                // Steps are created ahead of time; make the one coming into view show current state.
                (binding.viewPager2.adapter as? SetupAdapter)?.refreshStates()

                previousPosition = position
            }
        })

        binding.buttonNext.setOnClickListener {
            val index = binding.viewPager2.currentItem
            val currentPage = pages[index]

            val warningMessages =
                mutableListOf<Triple<Int, Int, Int>>() // title, description, helpLink

            currentPage.pageButtons?.forEach { button ->
                if (button.hasWarning || button.isUnskippable) {
                    val buttonState = button.buttonState()
                    if (buttonState == ButtonState.BUTTON_ACTION_COMPLETE) {
                        return@forEach
                    }

                    if (button.isUnskippable) {
                        MessageDialogFragment.newInstance(
                            activity = requireActivity(),
                            titleId = button.warningTitleId,
                            descriptionId = button.warningDescriptionId,
                            helpLinkId = button.warningHelpLinkId
                        ).show(childFragmentManager, MessageDialogFragment.TAG)
                        return@setOnClickListener
                    }

                    if (!hasBeenWarned[index]) {
                        warningMessages.add(
                            Triple(
                                button.warningTitleId,
                                button.warningDescriptionId,
                                button.warningHelpLinkId
                            )
                        )
                    }
                }
            }

            if (warningMessages.isNotEmpty()) {
                SetupWarningDialogFragment.newInstance(
                    warningMessages.map { it.first }.toIntArray(),
                    warningMessages.map { it.second }.toIntArray(),
                    warningMessages.map { it.third }.toIntArray(),
                    index
                ).show(childFragmentManager, SetupWarningDialogFragment.TAG)
                return@setOnClickListener
            }
            pageForward()
        }
        binding.buttonBack.setOnClickListener { pageBackward() }


        if (savedInstanceState != null) {
            val nextIsVisible = savedInstanceState.getBoolean(KEY_NEXT_VISIBILITY)
            val backIsVisible = savedInstanceState.getBoolean(KEY_BACK_VISIBILITY)
            hasBeenWarned = savedInstanceState.getBooleanArray(KEY_HAS_BEEN_WARNED)
                ?: BooleanArray(pages.size)

            if (nextIsVisible) {
                binding.buttonNext.visibility = View.VISIBLE
            }
            if (backIsVisible) {
                binding.buttonBack.visibility = View.VISIBLE
            }
        } else {
            hasBeenWarned = BooleanArray(pages.size)
        }

        setInsets()
    }


    override fun onResume() {
        super.onResume()
        // Refreshes button completion state (e.g. after returning from the driver manager,
        // which - unlike the file-picker buttons on this screen - doesn't call back directly).
        if (_binding != null) {
            checkForButtonState.invoke()
            (binding.viewPager2.adapter as? SetupAdapter)?.refreshStates()
        }
    }

    override fun onStop() {
        super.onStop()
        NativeConfig.saveGlobalConfig()
    }

    override fun onSaveInstanceState(outState: Bundle) {
        super.onSaveInstanceState(outState)
        // onSaveInstanceState() can fire after onDestroyView() has already cleared _binding
        // (the fragment instance can outlive its view, e.g. while sitting inactive in another
        // fragment's back stack) - same guard already used in onResume() above.
        if (_binding != null) {
            outState.putBoolean(KEY_NEXT_VISIBILITY, binding.buttonNext.isVisible)
            outState.putBoolean(KEY_BACK_VISIBILITY, binding.buttonBack.isVisible)
        }
        // The state can be saved before onViewCreated() ran (activity stopped while this
        // fragment was still being created), so the array may not exist yet.
        if (::hasBeenWarned.isInitialized) {
            outState.putBooleanArray(KEY_HAS_BEEN_WARNED, hasBeenWarned)
        }
    }

    override fun onDestroyView() {
        super.onDestroyView()
        _binding = null
    }

    private var migrationDone = false

    private val emulatorMigration = EmulatorMigrationFlow(this) {
        migrationDone = true
        checkForButtonState.invoke()
    }

    private val checkForButtonState: () -> Unit = {
        // pageButtonCallback is only assigned once a button has actually been tapped; guard
        // so this can also be called from onResume() (e.g. after returning from the driver
        // manager) without requiring that to have happened first.
        if (::pageButtonCallback.isInitialized) {
            val page = pages[binding.viewPager2.currentItem]
            page.pageButtons?.forEach {
                if (it.buttonState() == ButtonState.BUTTON_ACTION_COMPLETE) {
                    pageButtonCallback.onStepCompleted(
                        it.titleId,
                        pageFullyCompleted = false
                    )
                }

                if (page.pageSteps() == PageState.COMPLETE) {
                    pageButtonCallback.onStepCompleted(0, pageFullyCompleted = true)
                }
            }
        }
    }

    @RequiresApi(Build.VERSION_CODES.TIRAMISU)
    private val permissionLauncher =
        registerForActivityResult(ActivityResultContracts.RequestPermission()) {
            if (it) {
                checkForButtonState.invoke()
            }

            if (!it &&
                !shouldShowRequestPermissionRationale(Manifest.permission.POST_NOTIFICATIONS)
            ) {
                PermissionDeniedDialogFragment().show(
                    childFragmentManager,
                    PermissionDeniedDialogFragment.TAG
                )
            }
        }


    val getProdKey =
        registerForActivityResult(ActivityResultContracts.OpenDocument()) { result ->
            if (result != null) {
                mainActivity.processKey(result, "keys")
                if (NativeLibrary.areKeysPresent()) {
                    checkForButtonState.invoke()
                }
            }
        }

    val getFirmware =
        registerForActivityResult(ActivityResultContracts.OpenDocument()) { result ->
            if (result != null) {
                mainActivity.processFirmware(result) {
                    if (NativeLibrary.isFirmwareAvailable()) {
                        checkForButtonState.invoke()
                    }
                }
            }
        }

    val getLosslessDll =
        registerForActivityResult(ActivityResultContracts.OpenDocument()) { result ->
            if (result == null) {
                return@registerForActivityResult
            }

            val resultStrings = resources.getStringArray(R.array.losslessDllResults)
            ProgressDialogFragment.newInstance(
                requireActivity(),
                R.string.lossless_scaling_installing,
                false
            ) { _, _ ->
                val installResult = LosslessScalingHelper.install(result)
                if (installResult == LosslessScalingHelper.RESULT_OK) {
                    getString(R.string.lossless_scaling_install_success)
                } else {
                    MessageDialogFragment.newInstance(
                        titleId = R.string.lossless_scaling_install_failed,
                        descriptionString = resultStrings[installResult]
                    )
                }
            }.apply {
                onDialogComplete = { checkForButtonState.invoke() }
            }.show(parentFragmentManager, ProgressDialogFragment.TAG)
        }

    val getGamesDirectory =
        registerForActivityResult(ActivityResultContracts.OpenDocumentTree()) { result ->
            if (result != null) {
                mainActivity.processGamesDir(result)
            }
        }

    // The redesigned interface opens setup with a welcome screen laid over the steps.
    private fun showModernWelcome() {
        if (!UiMode.isModern(requireContext())) {
            return
        }
        // The steps sit on the same dark surface as the welcome screen and the rest of the app.
        binding.root.setBackgroundColor(LemonColors.Background.toArgb())
        val welcome = ComposeView(requireContext()).apply {
            id = R.id.setup_welcome_compose
            setViewCompositionStrategy(ViewCompositionStrategy.DisposeOnViewTreeLifecycleDestroyed)
            setContent {
                var shown by rememberSaveable { mutableStateOf(true) }
                if (shown) {
                    ModernWelcomeScreen(onStart = { shown = false })
                }
            }
        }
        (binding.root as ViewGroup).addView(
            welcome,
            ViewGroup.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT)
        )
    }

    private fun finishSetup() {
        PreferenceManager.getDefaultSharedPreferences(LemonApplication.appContext)
            .edit()
            .putBoolean(Settings.PREF_FIRST_APP_LAUNCH, false)
            .apply()

        gamesViewModel.reloadGames(directoriesChanged = true, firstStartup = false)

        mainActivity.finishSetup(binding.root.findNavController())
    }

    fun pageForward() {
        if (_binding != null) {
            binding.viewPager2.currentItem += 1
        }
    }

    fun pageBackward() {
        if (_binding != null) {
            binding.viewPager2.currentItem -= 1
        }
    }

    fun setPageWarned(page: Int) {
        hasBeenWarned[page] = true
    }

    private fun setInsets() =
        ViewCompat.setOnApplyWindowInsetsListener(
            binding.root
        ) { _: View, windowInsets: WindowInsetsCompat ->
            val barInsets =
                windowInsets.getInsets(WindowInsetsCompat.Type.systemBars())
            val cutoutInsets =
                windowInsets.getInsets(WindowInsetsCompat.Type.displayCutout())

            val leftPadding = barInsets.left + cutoutInsets.left
            val topPadding = barInsets.top + cutoutInsets.top
            val rightPadding = barInsets.right + cutoutInsets.right
            val bottomPadding = barInsets.bottom + cutoutInsets.bottom

            if (resources.getBoolean(R.bool.small_layout)) {
                binding.viewPager2
                    .updatePadding(
                        left = leftPadding,
                        top = topPadding,
                        right = rightPadding
                    )
                binding.constraintButtons
                    .updatePadding(
                        left = leftPadding,
                        right = rightPadding,
                        bottom = bottomPadding
                    )
            } else {
                binding.viewPager2.updatePadding(
                    top = topPadding,
                    bottom = bottomPadding
                )
                binding.constraintButtons
                    .updatePadding(
                        left = leftPadding,
                        right = rightPadding,
                        bottom = bottomPadding
                    )
            }
            windowInsets
        }
}
