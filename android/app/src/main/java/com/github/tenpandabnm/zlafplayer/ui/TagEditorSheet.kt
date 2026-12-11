package com.github.tenpandabnm.zlafplayer.ui

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import com.github.tenpandabnm.zlafplayer.network.MetadataLookup

data class TagEditorFields(
    val title: String = "",
    val artist: String = "",
    val album: String = "",
    val year: String = "",
    val genre: String = "",
    val trackNumber: String = "",
    val comment: String = "",
)

@Composable
fun TagEditorDialog(
    fileName: String,
    initial: TagEditorFields,
    onlineLookupEnabled: Boolean,
    lookupRunning: Boolean,
    lookupCandidates: List<MetadataLookup.Candidate>,
    onDismiss: () -> Unit,
    onLookup: (TagEditorFields) -> Unit,
    onApplyCandidate: (MetadataLookup.Candidate) -> Unit,
    onPickCover: () -> Unit,
    onSaveCopy: (TagEditorFields) -> Unit,
) {
    var fields by remember(initial, fileName) { mutableStateOf(initial) }
  var showCandidates by remember { mutableStateOf(false) }

    AlertDialog(
        onDismissRequest = onDismiss,
        title = { Text("Edit tags") },
        text = {
            Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                Text(fileName, style = androidx.compose.material3.MaterialTheme.typography.labelMedium)
                Field("Title", fields.title) { fields = fields.copy(title = it) }
                Field("Artist", fields.artist) { fields = fields.copy(artist = it) }
                Field("Album", fields.album) { fields = fields.copy(album = it) }
                Field("Year", fields.year) { fields = fields.copy(year = it) }
                Field("Genre", fields.genre) { fields = fields.copy(genre = it) }
                Field("Track #", fields.trackNumber) { fields = fields.copy(trackNumber = it) }
                Field("Comment", fields.comment) { fields = fields.copy(comment = it) }
                Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    OutlinedButton(onClick = onPickCover, modifier = Modifier.weight(1f)) { Text("Cover art") }
                    OutlinedButton(
                        onClick = {
                            if (onlineLookupEnabled) {
                                onLookup(fields)
                                showCandidates = true
                            }
                        },
                        enabled = onlineLookupEnabled && !lookupRunning,
                        modifier = Modifier.weight(1f),
                    ) {
                        if (lookupRunning) CircularProgressIndicator(strokeWidth = 2.dp) else Text("Lookup")
                    }
                }
                if (!onlineLookupEnabled) {
                    Text("Enable online lookup in Settings to search MusicBrainz and iTunes.")
                }
            }
        },
        confirmButton = {
            Row {
                TextButton(onClick = onDismiss) { Text("Cancel") }
                Button(onClick = { onSaveCopy(fields) }) { Text("Save copy") }
            }
        },
    )

    if (showCandidates && lookupCandidates.isNotEmpty()) {
        AlertDialog(
            onDismissRequest = { showCandidates = false },
            title = { Text("Lookup results") },
            text = {
                LazyColumn(Modifier.heightIn(max = 280.dp)) {
                    items(lookupCandidates) { candidate ->
                        TextButton(
                            onClick = {
                                onApplyCandidate(candidate)
                                fields = fields.copy(
                                    title = candidate.title.ifBlank { fields.title },
                                    artist = candidate.artist.ifBlank { fields.artist },
                                    album = candidate.album.ifBlank { fields.album },
                                    year = candidate.year.ifBlank { fields.year },
                                    genre = candidate.genre.ifBlank { fields.genre },
                                )
                                showCandidates = false
                            },
                            modifier = Modifier.fillMaxWidth(),
                        ) {
                            Text("${candidate.title} — ${candidate.artist} (${candidate.source})")
                        }
                    }
                }
            },
            confirmButton = { TextButton(onClick = { showCandidates = false }) { Text("Close") } },
        )
    }
}

@Composable
private fun Field(label: String, value: String, onValue: (String) -> Unit) {
    OutlinedTextField(
        value = value,
        onValueChange = onValue,
        label = { Text(label) },
        singleLine = label != "Comment",
        modifier = Modifier.fillMaxWidth(),
    )
}