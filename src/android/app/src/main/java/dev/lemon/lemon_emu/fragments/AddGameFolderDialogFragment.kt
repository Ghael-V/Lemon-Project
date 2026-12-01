// SPDX-FileCopyrightText: Copyright 2025 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

// SPDX-FileCopyrightText: 2025 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

package dev.lemon.lemon_emu.fragments

import android.app.Dialog
import android.content.DialogInterface
import android.net.Uri
import android.os.Bundle
import androidx.fragment.app.DialogFragment
import androidx.fragment.app.activityViewModels
import com.google.android.material.dialog.MaterialAlertDialogBuilder
import dev.lemon.lemon_emu.R
import dev.lemon.lemon_emu.databinding.DialogAddFolderBinding
import dev.lemon.lemon_emu.model.GameDir
import dev.lemon.lemon_emu.model.GamesViewModel
import dev.lemon.lemon_emu.model.HomeViewModel

class AddGameFolderDialogFragment : DialogFragment() {
    private val homeViewModel: HomeViewModel by activityViewModels()
    private val gamesViewModel: GamesViewModel by activityViewModels()

    override fun onCreateDialog(savedInstanceState: Bundle?): Dialog {
        val binding = DialogAddFolderBinding.inflate(layoutInflater)
        val folderUriString = requireArguments().getString(FOLDER_URI_STRING)
        if (folderUriString == null) {
            dismiss()
        }
        binding.path.text = Uri.parse(folderUriString).path

        return MaterialAlertDialogBuilder(requireContext())
            .setTitle(R.string.add_game_folder)
            .setPositiveButton(android.R.string.ok) { _: DialogInterface, _: Int ->
                val newGameDir = GameDir.newBuilder()
                    .setPath(folderUriString!!)
                    .setDeepScan(binding.deepScanSwitch.isChecked)
                    .build()
                val calledFromGameFragment = requireArguments().getBoolean(
                    "calledFromGameFragment",
                    false
                )
                // Taken now: the folder is added after the dialog is gone, and resolving the
                // view model from a detached fragment threw.
                val home = homeViewModel
                val job = gamesViewModel.addFolder(newGameDir, calledFromGameFragment)
                job.invokeOnCompletion {
                    home.setGamesDirSelected(true)
                }
            }
            .setNegativeButton(android.R.string.cancel, null)
            .setView(binding.root)
            .show()
    }

    companion object {
        const val TAG = "AddGameFolderDialogFragment"

        private const val FOLDER_URI_STRING = "FolderUriString"

        fun newInstance(folderUriString: String, calledFromGameFragment: Boolean): AddGameFolderDialogFragment {
            val args = Bundle()
            args.putString(FOLDER_URI_STRING, folderUriString)
            args.putBoolean("calledFromGameFragment", calledFromGameFragment)
            val fragment = AddGameFolderDialogFragment()
            fragment.arguments = args
            return fragment
        }
    }
}
