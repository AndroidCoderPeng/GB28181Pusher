package com.pengxh.media

import com.pengxh.media.session.SessionCoordinator
import com.pengxh.media.session.SessionEffect
import com.pengxh.media.session.SessionState
import junit.framework.TestCase.assertEquals
import junit.framework.TestCase.assertFalse
import junit.framework.TestCase.assertTrue
import org.junit.Test
import java.util.concurrent.CountDownLatch

class SessionCoordinatorTest {
    @Test
    fun `1000 marks registered without effects`() {
        val coordinator = SessionCoordinator()
        val effects = coordinator.onSipEvent(1000)
        assertTrue(coordinator.currentState.isRegistered)
        assertTrue(effects.isEmpty())
    }

    @Test
    fun `2100 starts pushing and injects parameter sets after sync`() {
        val coordinator = SessionCoordinator()
        val effects = coordinator.onSipEvent(2100)
        assertTrue(coordinator.currentState.isPushing)
        assertEquals(
            listOf(SessionEffect.SyncMediaPipeline, SessionEffect.InjectVideoParameterSets),
            effects
        )
    }

    @Test
    fun `2101 stops pushing but keeps recording`() {
        val coordinator = SessionCoordinator()
        coordinator.setRecording(true)
        coordinator.onSipEvent(2100)

        val effects = coordinator.onSipEvent(2101)
        val state = coordinator.currentState
        assertFalse(state.isPushing)
        assertTrue(state.isRecording)
        assertTrue(state.needPipeline)
        assertEquals(
            listOf(SessionEffect.SyncMediaPipeline, SessionEffect.StopIntercom),
            effects
        )
    }

    @Test
    fun `201 stops pushing and keeps recording`() {
        val coordinator = SessionCoordinator()
        coordinator.onSipEvent(1000)
        coordinator.setRecording(true)
        coordinator.onSipEvent(2100)

        val effects = coordinator.onSipEvent(201)
        val state = coordinator.currentState
        assertFalse(state.isRegistered)
        assertFalse(state.isPushing)
        assertTrue(state.isRecording)
        assertEquals(
            listOf(
                SessionEffect.SyncMediaPipeline,
                SessionEffect.StopIntercom,
                SessionEffect.ReleaseMuxer
            ),
            effects
        )
    }

    @Test
    fun `registration failures stop pushing and keep recording`() {
        listOf(408, 0, 2001, 2003, 2007, 3005).forEach { code ->
            val coordinator = SessionCoordinator()
            coordinator.onSipEvent(1000)
            coordinator.setRecording(true)
            coordinator.onSipEvent(2100)

            val effects = coordinator.onSipEvent(code)
            val state = coordinator.currentState
            assertFalse("code=$code", state.isRegistered)
            assertFalse("code=$code", state.isPushing)
            assertTrue("code=$code", state.isRecording)
            assertEquals(
                "code=$code",
                listOf(
                    SessionEffect.SyncMediaPipeline,
                    SessionEffect.StopIntercom,
                    SessionEffect.ReleaseMuxer
                ),
                effects
            )
        }
    }

    @Test
    fun `intercom events update state and effects`() {
        val coordinator = SessionCoordinator()

        val startEffects = coordinator.onSipEvent(2200)
        assertTrue(coordinator.currentState.isIntercomActive)
        assertEquals(
            listOf(SessionEffect.StopIntercom, SessionEffect.StartIntercom),
            startEffects
        )

        val stopEffects = coordinator.onSipEvent(2201)
        assertFalse(coordinator.currentState.isIntercomActive)
        assertEquals(listOf(SessionEffect.StopIntercom), stopEffects)
    }

    @Test
    fun `recording toggle does not disturb pushing`() {
        val coordinator = SessionCoordinator()
        coordinator.onSipEvent(2100)

        val startEffects = coordinator.setRecording(true)
        assertTrue(coordinator.currentState.isPushing)
        assertTrue(coordinator.currentState.isRecording)
        assertEquals(
            listOf(SessionEffect.StartRecording, SessionEffect.SyncMediaPipeline),
            startEffects
        )
        assertTrue(coordinator.setRecording(true).isEmpty())

        val stopEffects = coordinator.setRecording(false)
        assertTrue(coordinator.currentState.isPushing)
        assertFalse(coordinator.currentState.isRecording)
        assertEquals(
            listOf(SessionEffect.StopRecording, SessionEffect.SyncMediaPipeline),
            stopEffects
        )
    }

    @Test
    fun `guard flags follow registered and recording state`() {
        val coordinator = SessionCoordinator()
        assertTrue(coordinator.currentState.canSwitchCodec)
        assertTrue(coordinator.currentState.canModifyConfig)

        coordinator.onSipEvent(1000)
        assertFalse(coordinator.currentState.canSwitchCodec)
        assertFalse(coordinator.currentState.canModifyConfig)

        coordinator.onSipEvent(201)
        coordinator.setRecording(true)
        assertFalse(coordinator.currentState.canSwitchCodec)
        assertTrue(coordinator.currentState.canModifyConfig)

        coordinator.setRecording(false)
        assertTrue(coordinator.currentState.canSwitchCodec)
        assertTrue(coordinator.currentState.canModifyConfig)
    }

    @Test
    fun `unknown sip event changes nothing`() {
        val coordinator = SessionCoordinator()
        val before = coordinator.currentState
        val effects = coordinator.onSipEvent(9999)
        assertTrue(effects.isEmpty())
        assertEquals(before, coordinator.currentState)
    }

    @Test
    fun `reset clears all session state`() {
        val coordinator = SessionCoordinator()
        coordinator.onSipEvent(1000)
        coordinator.setRecording(true)
        coordinator.onSipEvent(2100)
        coordinator.onSipEvent(2200)

        coordinator.reset()
        assertEquals(SessionState(), coordinator.currentState)
    }

    @Test
    fun `concurrent transitions never lose updates`() {
        val coordinator = SessionCoordinator()
        val start = CountDownLatch(1)
        val done = CountDownLatch(2)
        val threads = listOf(
            Thread {
                start.await()
                repeat(2000) { coordinator.onSipEvent(1000) }
                done.countDown()
            },
            Thread {
                start.await()
                repeat(2000) { coordinator.setRecording(true) }
                done.countDown()
            }
        )
        threads.forEach { it.start() }
        start.countDown()
        done.await()

        val state = coordinator.currentState
        assertTrue(state.isRegistered)
        assertTrue(state.isRecording)
    }
}
