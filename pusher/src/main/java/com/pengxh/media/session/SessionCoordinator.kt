package com.pengxh.media.session

/**
 * 会话状态与决策的纯 Kotlin 协调器。
 *
 * 线程安全：所有状态迁移（读-改-写）在同一把锁内串行完成，可从任意线程调用；
 * [currentState] 返回不可变快照，[state] 为 @Volatile，读侧无锁、不阻塞采集/回调线程。
 */
class SessionCoordinator {

    private val lock = Any()

    @Volatile
    private var state = SessionState()

    val currentState: SessionState get() = state

    fun onSipEvent(code: Int): List<SessionEffect> {
        synchronized(lock) {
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
    }

    /**
     * 调用方须已持有 [lock]
     * */
    private fun update(newState: SessionState, vararg effects: SessionEffect): List<SessionEffect> {
        state = newState
        return effects.toList()
    }

    fun setRecording(recording: Boolean): List<SessionEffect> {
        synchronized(lock) {
            return if (state.isRecording == recording) {
                emptyList()
            } else if (recording) {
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
    }

    fun reset() = synchronized(lock) {
        state = SessionState()
    }
}