package com.pengxh.media.session

class SessionCoordinator {

    @Volatile
    private var state = SessionState()

    val currentState: SessionState get() = state

    fun onSipEvent(code: Int): List<SessionEffect> {
        return when (code) {
            1000 -> update(state.copy(isRegistered = true))

            201 -> update(
                state.copy(isRegistered = false, isPushing = false, isIntercomActive = false),
                SessionEffect.SyncMediaPipeline,
                SessionEffect.StopIntercom,
                SessionEffect.ReleaseMuxer
            )

            2100 -> update(
                state.copy(isPushing = true),
                SessionEffect.SyncMediaPipeline,
                SessionEffect.InjectVideoParameterSets
            )

            2101 -> update(
                state.copy(isPushing = false, isIntercomActive = false),
                SessionEffect.SyncMediaPipeline,
                SessionEffect.StopIntercom
            )

            2200 -> update(
                state.copy(isIntercomActive = true),
                SessionEffect.StopIntercom,
                SessionEffect.StartIntercom
            )

            2201 -> update(
                state.copy(isIntercomActive = false),
                SessionEffect.StopIntercom
            )

            408, 0, 2001, 2003, 2007, 3005 -> update(
                state.copy(isRegistered = false, isPushing = false, isIntercomActive = false),
                SessionEffect.SyncMediaPipeline,
                SessionEffect.StopIntercom,
                SessionEffect.ReleaseMuxer
            )

            else -> emptyList()
        }
    }

    private fun update(newState: SessionState, vararg effects: SessionEffect): List<SessionEffect> {
        state = newState
        return effects.toList()
    }

    fun setRecording(recording: Boolean): List<SessionEffect> {
        if (state.isRecording == recording) {
            return emptyList()
        }
        return if (recording) {
            update(
                state.copy(isRecording = true),
                SessionEffect.StartRecording,
                SessionEffect.SyncMediaPipeline
            )
        } else {
            update(
                state.copy(isRecording = false),
                SessionEffect.StopRecording,
                SessionEffect.SyncMediaPipeline
            )
        }
    }

    fun reset() {
        state = SessionState()
    }
}