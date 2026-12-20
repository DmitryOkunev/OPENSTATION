package com.openstation.launcher

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class WizardLaunchPolicyTest {
    @Test
    fun `only manual setup asks the daemon to preserve a pending OTA notice`() {
        assertEquals("""{"manual":true}""", WizardLaunchPolicy.completionPayload(manual = true))
        assertEquals("{}", WizardLaunchPolicy.completionPayload(manual = false))
    }

    @Test
    fun `web completion must not close a manual wizard or interrupt a local save`() {
        assertTrue(WizardLaunchPolicy.shouldCloseAfterWebSetup(false, false, false, true, false))
        assertFalse(WizardLaunchPolicy.shouldCloseAfterWebSetup(true, false, false, true, false))
        assertFalse(WizardLaunchPolicy.shouldCloseAfterWebSetup(false, true, false, true, false))
        assertFalse(WizardLaunchPolicy.shouldCloseAfterWebSetup(false, false, true, true, false))
        assertFalse(WizardLaunchPolicy.shouldCloseAfterWebSetup(false, false, null, true, false))
        assertFalse(WizardLaunchPolicy.shouldCloseAfterWebSetup(false, false, false, false, false))
        assertFalse(WizardLaunchPolicy.shouldCloseAfterWebSetup(false, false, false, true, true))
    }

    @Test
    fun `reinstall or reflash of launcher package forces setup wizard`() {
        assertTrue(WizardLaunchPolicy.shouldForceSetupAfterInstall(0L, 1_000L, postOtaPending = false))
        assertTrue(WizardLaunchPolicy.shouldForceSetupAfterInstall(1_000L, 2_000L, postOtaPending = false))
        assertFalse(WizardLaunchPolicy.shouldForceSetupAfterInstall(1_000L, 1_000L, postOtaPending = false))
        assertFalse(WizardLaunchPolicy.shouldForceSetupAfterInstall(0L, 0L, postOtaPending = false))
    }

    @Test
    fun `post ota confirmation owns the launch even after apk replacement`() {
        assertFalse(WizardLaunchPolicy.shouldForceSetupAfterInstall(1_000L, 2_000L, postOtaPending = true))
        assertFalse(WizardLaunchPolicy.shouldOpenWizard(2, 3, postOtaPending = true))
    }

    @Test
    fun `wizard version bump reopens wizard once`() {
        assertTrue(WizardLaunchPolicy.shouldOpenWizard(0, 3, postOtaPending = false))
        assertTrue(WizardLaunchPolicy.shouldOpenWizard(2, 3, postOtaPending = false))
        assertFalse(WizardLaunchPolicy.shouldOpenWizard(3, 3, postOtaPending = false))
    }
}
