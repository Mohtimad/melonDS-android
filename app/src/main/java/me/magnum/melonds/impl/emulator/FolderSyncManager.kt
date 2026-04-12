package me.magnum.melonds.impl.emulator

import android.content.Context
import android.net.Uri
import android.webkit.MimeTypeMap
import androidx.documentfile.provider.DocumentFile
import java.io.File

class FolderSyncManager(
    private val context: Context,
    private val internalSyncDirectoryName: String,
    private val internalImageFileName: String,
) {

    data class PreparedFolderSync(
        val imagePath: String,
        val folderPath: String,
    )

    fun prepareSync(treeUri: Uri): PreparedFolderSync? {
        val sourceRoot = DocumentFile.fromTreeUri(context, treeUri) ?: return null
        val internalSyncDirectory = File(context.filesDir, internalSyncDirectoryName)

        recreateDirectory(internalSyncDirectory)
        importDirectory(sourceRoot, internalSyncDirectory)

        return PreparedFolderSync(
            imagePath = File(context.filesDir, internalImageFileName).absolutePath,
            folderPath = internalSyncDirectory.absolutePath,
        )
    }

    fun exportSync(treeUri: Uri) {
        val destinationRoot = DocumentFile.fromTreeUri(context, treeUri) ?: return
        val internalSyncDirectory = File(context.filesDir, internalSyncDirectoryName)
        if (!internalSyncDirectory.exists() || !internalSyncDirectory.isDirectory) {
            return
        }

        exportDirectory(internalSyncDirectory, destinationRoot)
    }

    private fun importDirectory(source: DocumentFile, destination: File) {
        source.listFiles().forEach { document ->
            val documentName = document.name ?: return@forEach
            val destinationFile = File(destination, documentName)

            if (document.isDirectory) {
                if (!destinationFile.exists()) {
                    destinationFile.mkdirs()
                }
                importDirectory(document, destinationFile)
            } else if (document.isFile) {
                destinationFile.parentFile?.mkdirs()
                context.contentResolver.openInputStream(document.uri)?.use { input ->
                    destinationFile.outputStream().use { output ->
                        input.copyTo(output)
                    }
                }
            }
        }
    }

    private fun exportDirectory(source: File, destination: DocumentFile) {
        val sourceFiles = source.listFiles().orEmpty()
        val sourceByName = sourceFiles.associateBy { it.name }

        destination.listFiles().forEach { document ->
            val documentName = document.name ?: return@forEach
            val sourceFile = sourceByName[documentName]

            if (sourceFile == null) {
                document.delete()
                return@forEach
            }

            if (document.isDirectory != sourceFile.isDirectory) {
                document.delete()
            }
        }

        sourceFiles.forEach { sourceFile ->
            if (sourceFile.isDirectory) {
                var targetDirectory = destination.findFile(sourceFile.name)
                if (targetDirectory?.isFile == true) {
                    targetDirectory.delete()
                    targetDirectory = null
                }
                if (targetDirectory == null) {
                    targetDirectory = destination.createDirectory(sourceFile.name)
                }
                if (targetDirectory != null) {
                    exportDirectory(sourceFile, targetDirectory)
                }
            } else {
                var targetFile = destination.findFile(sourceFile.name)
                if (targetFile?.isDirectory == true) {
                    targetFile.delete()
                    targetFile = null
                }
                if (targetFile == null) {
                    targetFile = destination.createFile(getMimeType(sourceFile.name), sourceFile.name)
                }
                if (targetFile != null) {
                    context.contentResolver.openOutputStream(targetFile.uri)?.use { output ->
                        sourceFile.inputStream().use { input ->
                            input.copyTo(output)
                        }
                    }
                }
            }
        }
    }

    private fun recreateDirectory(directory: File) {
        if (directory.exists()) {
            directory.deleteRecursively()
        }
        directory.mkdirs()
    }

    private fun getMimeType(fileName: String): String {
        val extension = fileName.substringAfterLast('.', "").lowercase()
        return MimeTypeMap.getSingleton().getMimeTypeFromExtension(extension) ?: "application/octet-stream"
    }
}
