// SPDX-License-Identifier: MIT
package dev.perinkpheral.core

/** A failure described for a person: from the build, the checks or the command line. The catcher shows the message alone. */
class BuildError(message: String) : Exception(message)
