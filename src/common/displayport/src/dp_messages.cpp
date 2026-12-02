/*
 * SPDX-FileCopyrightText: Copyright (c) 2010-2026 NVIDIA CORPORATION & AFFILIATES. All rights reserved.
 * SPDX-License-Identifier: MIT
 *
 * Permission is hereby granted, free of charge, to any person obtaining a
 * copy of this software and associated documentation files (the "Software"),
 * to deal in the Software without restriction, including without limitation
 * the rights to use, copy, modify, merge, publish, distribute, sublicense,
 * and/or sell copies of the Software, and to permit persons to whom the
 * Software is furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL
 * THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
 * FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
 * DEALINGS IN THE SOFTWARE.
 */

/******************************* DisplayPort *******************************\
*                                                                           *
* Module: dp_messages.cpp                                                   *
*    Encoding for aux common messages.                                      *
*                                                                           *
\***************************************************************************/
#include "dp_internal.h"
#include "dp_bitstream.h"
#include "dp_splitter.h"
#include "dp_messages.h"
#include "dp_messagecodings.h"
#include "dp_merger.h"
#include "dp_list.h"
#include "dp_tracing.h"
#include "dp_printf.h"
#include "dp_regkeydatabase.h"

using namespace DisplayPort;
namespace DisplayPort
{
    GenericMessageCompletion::GenericMessageCompletion() :
        failed(false), completed(false)
    {
        // Initialize nakData seperately.
        nakData.reason      = NakUndefined;
        nakData.nak_data    = 0;
        // nakData.guid is initalized in its own constructor.
    }
    void GenericMessageCompletion::messageFailed(MessageManager::Message * from, NakData * data)
    {
        nakData = *data;
        failed = true;
        completed = true;
    }
    void GenericMessageCompletion::messageCompleted(MessageManager::Message * from)
    {
        failed = false;
        completed = true;
    }
};

//
//     Transmit a message and wait for the response in place.
//
bool MessageManager::send(MessageManager::Message * message, NakData & nakData)
{
    if (isBeingDestroyed)
        return false;

    GenericMessageCompletion completion;


    NvU64 startTime, elapsedTime;
    message->bBusyWaiting = true;
    message->setMessagePriority(NV_DP_SBMSG_PRIORITY_LEVEL_1);
    hal->updateDPCDOfflineRetryOnNack();
    if (hal->isDpcdOffline())
    {
        DP_PRINTF(DP_WARNING, "DP-MM> Device went offline SBM request failed");
        // setting Nak reason to Timeout, as we haven't received any reply from the device and device went offline
        completion.nakData.reason = NakTimeout;
        completion.failed = true;
        nakData = completion.nakData;
        return false;
    }

    //
    // post() drops the message while paused, so waiting here would only burn
    // DPCD_MESSAGE_REPLY_TIMEOUT and then call expired() on a message that was
    // never sent. post() also clears parent, so expired() would trip its own
    // DP_ASSERT(parent) on checked builds.
    //
    // Report NakUndefined rather than NakTimeout: callers treat a timeout as
    // "try again" (see DeviceImpl::inferLeafLink() and inferPathConstraints(),
    // which loop 7 times on NakDefer/NakTimeout), but nothing can be
    // transmitted until resume, so they must fail out on the first attempt.
    //
    if (isPaused)
    {
        DP_PRINTF(DP_WARNING, "DP-MM> MessageManager is paused, SBM request failed (ID = %02X)",
                  message->requestIdentifier);
        completion.nakData.reason = NakUndefined;
        completion.failed = true;
        nakData = completion.nakData;
        return false;
    }

    post(message, &completion);
    startTime = timer->getTimeUs();
    sendDepth++;
    do
    {
        hal->updateDPCDOfflineRetryOnNack();
        if (hal->isDpcdOffline())
        {
            NvU64 packedAddr = ((message->state).target).pack();
            DP_PRINTF(DP_WARNING, "DP-MM> Device went offline while waiting for reply and so ignoring message %p (ID = %02X, target = " DP_ADDR_FMT ")",
                      message, message->requestIdentifier, DP_ADDR_ARGS(packedAddr));
            DP_USED(packedAddr);
            completion.nakData.reason = NakDpcdFail;
            nakData = completion.nakData;
            completion.failed = true;
            message->sink = NULL;
            if (message->parent)
            {
                message->parent->awaitingReplyDownRequest.remove(message);
            }
            break;
        }

        hal->notifyIRQ();
        if (hal->interruptDownReplyReady())
            IRQDownReply();

        if (completion.completed)
        {
            nakData = completion.nakData;
            message->sink = NULL;
            if (message->parent)
            {
                message->parent->awaitingReplyDownRequest.remove(message);
            }
            break;
        }

        elapsedTime = timer->getTimeUs() - startTime;

        if (elapsedTime > (DPCD_MESSAGE_REPLY_TIMEOUT * 1000))
        {
            message->expired(NULL);
            nakData.reason = NakTimeout;
            message->sink = NULL;
            if (message->parent)
            {
                message->parent->awaitingReplyDownRequest.remove(message);
            }
            break;
        }

        // Sleep while processing timer callbacks
        timer->sleep(1);
    } while(true);
    sendDepth--;

    if (sendDepth == 0)
        processDeferredCompletions();

    message->bBusyWaiting = false;
    return !completion.failed;
}

//
// Drop every message still queued on messageList.
//
// A live asynchronous request still has an owner waiting on it. The nonblocking
// Device::getCurrentLinkConfig() path posts an EPR, sets eprPending and expects
// exactly one terminal callback to clear that flag, notify the client and free
// the request. Detaching the sink silently would strand all three: eprPending
// latches true, the EnumPathResMessage leaks because ~DeviceImpl() does not free
// it, and every later query on a reused DeviceImpl returns WARNING_PENDING.
//
// So fail each message back to its owner, while that owner is still valid, the
// same way ~MessageManager() does. isPaused is already set, so a re-entrant
// post() from inside the callback is a no-op.
//
// Each message is detached before its owner is notified: clear() cancels the
// reply timer, both splitters and any deferredCompletions entry holding this
// message, then unlinks it. That matters because processDeferredCompletions()
// asserts parent == this before invoking the sink it captured, so a deferred
// entry outliving the unlink would both trip the assert and virtual-call the
// very sink this change exists to stop using. Dropping sink first keeps a
// re-entrant path from notifying the same owner twice.
//
// Drain by head rather than with a saved next-pointer: messageFailed() can
// re-enter and unlink or free arbitrary siblings, so the iteration state has to
// live in the callback-stable list anchor, for the same reason ~MessageManager()
// drains these queues that way.
//
// See bug 6612564.
//
void MessageManager::clearOutstandingMessages(List & messageList)
{
    NakData nakUndef;
    nakUndef.reason = NakUndefined;

    while (!messageList.isEmpty())
    {
        Message                   * m    = (Message *)messageList.front();
        Message::MessageEventSink * sink = m->sink;

        m->sink = NULL;
        m->clear();

        if (sink)
            sink->messageFailed(m, &nakUndef);
    }
}

void MessageManager::pause()
{
    isPaused = true;

    //
    // Clear outstanding messages so a discovery retry / send timeout after
    // suspend cannot invoke a stale MessageEventSink (bug 6612564).
    //
    clearOutstandingMessages(notYetSentDownRequest);
    clearOutstandingMessages(notYetSentUpReply);
    clearOutstandingMessages(awaitingReplyDownRequest);
}

bool MessageManager::send(MessageManager::Message * message, Message::MessageEventSink * sink)
{
    if (isBeingDestroyed)
        return false;

    GenericMessageCompletion completion;
    Address::StringBuffer sb;
    DP_USED(sb);

    NvU64 startTime, elapsedTime;
    message->bBusyWaiting = true;
    message->setMessagePriority(NV_DP_SBMSG_PRIORITY_LEVEL_1);
    hal->updateDPCDOfflineRetryOnNack();
    if (hal->isDpcdOffline())
    {
        DP_PRINTF(DP_WARNING, "DP-MM> Device went offline SBM request failed");
        // setting Nak reason to Timeout, as we haven't received any reply from the device and device went offline
        completion.nakData.reason = NakTimeout;
        completion.failed = true;
        if(sink)
        {
            sink->messageFailed(message, &completion.nakData);
        }
        return false;
    }

    if (isPaused)
    {
        DP_PRINTF(DP_WARNING, "DP-MM> MessageManager is paused, SBM request failed (ID = %02X)",
                  message->requestIdentifier);
        //
        // Every other exit from this overload reports through the sink, and its
        // callers ignore the return value entirely - discovery, EDID and
        // DisplayID 2.x reads are driven purely by the callback - so a silent
        // false would leave those state machines waiting forever.
        //
        // Reporting here is safe: the sink parameter is the caller's own live
        // pointer, not message->sink, which is the stale one expired() used to
        // dereference.
        //
        // NakUndefined rather than NakTimeout, for the same reason as the
        // blocking overload above: BranchDetection and SinkDetection retry on
        // NakDefer/NakTimeout/NakLinkFailure, and nothing can be transmitted
        // until resume.
        //
        completion.nakData.reason = NakUndefined;
        completion.failed = true;
        if (sink)
        {
            sink->messageFailed(message, &completion.nakData);
        }
        return false;
    }

    post(message, &completion);
    startTime = timer->getTimeUs();
    sendDepth++;

    do
    {
        hal->updateDPCDOfflineRetryOnNack();
        if (hal->isDpcdOffline())
        {
            DP_PRINTF(DP_WARNING, "DP-MM> Device went offline while waiting for reply and so ignoring message %p (ID = %02X, target = %s)",
                      message, message->requestIdentifier, ((message->state).target).toString(sb));
            // setting Nak reason to Timeout, as we haven't received any reply from the device and device went offline
            completion.nakData.reason = NakTimeout;
            completion.failed = true;
            message->sink = NULL;
            if (message->parent)
            {
                message->parent->awaitingReplyDownRequest.remove(message);
                if (!message->parent->isBeingDestroyed)
                {
                    message->parent->clearPendingMsg();
                    message->parent->transmitAwaitingDownRequests();
                    message->parent->transmitAwaitingUpReplies();
                }
            }
            // Update message here since sink might potentially destroy it.
            message->bBusyWaiting = false;
            if(sink)
            {
                sink->messageFailed(message, &completion.nakData);
            }
            break;
        }

        hal->notifyIRQ();
        if (hal->interruptDownReplyReady())
            IRQDownReply();

        if (completion.completed)
        {
            // Update message here since sink might potentially destroy it.
            message->sink = NULL;
            if (message->parent)
            {
                message->parent->awaitingReplyDownRequest.remove(message);
            }
            message->bBusyWaiting = false;
            if(sink)
            {
                if(completion.failed == true)
                {
                    sink->messageFailed(message, &completion.nakData);
                }
                else
                {
                    sink->messageCompleted(message);
                }
            }
            break;
        }

        elapsedTime = timer->getTimeUs() - startTime;

         if (elapsedTime > (DPCD_MESSAGE_REPLY_TIMEOUT * 1000))
        {
            message->expired(NULL);
            //
            // message->expired() will call GenericMessageCompletion->messageFailed() where failed is set to true.
            // Calling explicitly caller's (sink) messageFailed() callback when there's NACK or TIMEOUT errors.
            //
            // Update message here since sink might potentially destroy it.
            message->sink = NULL;
            if (message->parent)
            {
                message->parent->awaitingReplyDownRequest.remove(message);
            }
            message->bBusyWaiting = false;
            if((completion.failed == true) && sink)
            {
                sink->messageFailed(message, &completion.nakData);
            }
            break;
        }

        // Sleep while processing timer callbacks
        timer->sleep(1);
    } while(true);
    sendDepth--;

    if (sendDepth == 0)
        processDeferredCompletions();

    return !completion.failed;

}

void MessageManager::processDeferredCompletions()
{
    if (bDrainingDeferred)
    {
        DP_PRINTF(DP_WARNING, "DP-MM> Recursive drain blocked");
        return;
    }

    //
    // Hard invariant: this must only run from the outermost send() exit,
    // i.e. when no busy-wait loop is active above us on the stack.
    //
    DP_ASSERT(sendDepth == 0);

    if (deferredCompletions.isEmpty())
        return;

    DP_PRINTF(DP_INFO, "DP-MM> Draining %u deferred callbacks",
              deferredCompletions.size());

    bDrainingDeferred = true;
    while (!deferredCompletions.isEmpty())
    {
        DeferredCompletion * dc =
            (DeferredCompletion *)deferredCompletions.front();
        deferredCompletions.remove(dc);

        Message *                   msg     = dc->message;
        Message::MessageEventSink * snk     = dc->sink;
        bool                        bFailed = dc->failed;
        NakData                     nak     = dc->nakData;
        delete dc;

        DP_ASSERT(snk && msg && msg->parent == this && "deferred msg unlinked before drain");

        if (bFailed)
            snk->messageFailed(msg, &nak);
        else
            snk->messageCompleted(msg);
    }
    bDrainingDeferred = false;
}

//
// Purge deferred-completion entries for a dying Message before its pointer
// is invalidated. Gated by the regkey: when deferred callbacks are disabled
// the queue is never populated, so purge is a no-op.
//
void MessageManager::purgeDeferredForMessage(Message * m)
{
    if (dpRegkeyDatabase.bDisableDeferredSBMCallbacks)
        return;

    if (!m)
        return;

    for (ListElement * i = deferredCompletions.begin(); i != deferredCompletions.end(); )
    {
        DeferredCompletion * dc = (DeferredCompletion *)i;
        i = i->next;                                        // advance before remove
        if (dc->message == m)
        {
            DP_PRINTF(DP_INFO,
                      "DP-MM> Purging deferred entry for dying msg=%p reqId=0x%02X", m, m->requestIdentifier);
            deferredCompletions.remove(dc);
            delete dc;
        }
    }
}

bool DisplayPort::extractGUID(BitStreamReader * reader, GUID * guid)
{
    for (unsigned i=0; i < 128; i += 8)
    {
        unsigned data;
        if (!reader->read(&data, 8))
        {
            return false;
        }

        guid->data[i/8] = (NvU8)data;
    }

    return true;
}

void  MessageManager::messagedReceived(IncomingTransactionManager * from, EncodedMessage * message)
{
    if (isBeingDestroyed)
        return;

    if (from == &mergerUpRequest)
    {
        onUpRequestReceived(true, message);
    }
    else
    {
        onDownReplyReceived(true, message);
    }
}

void MessageManager::Message::splitterFailed(OutgoingTransactionManager * from)
{
    //
    //  Message failed
    //
    NakData nakData;
    nakData.reason = NakTimeout;
    MessageManager * parent = this->parent;

    if (sink)
    {
        if (!dpRegkeyDatabase.bDisableDeferredSBMCallbacks &&
            parent->sendDepth > 0 && !this->bBusyWaiting)
        {
            DP_PRINTF(DP_INFO,
                      "DP-MM> Deferred messageFailed (splitter) for msg=%p reqId=0x%02X depth=%u",
                      this, this->requestIdentifier, parent->sendDepth);
            DeferredCompletion * dc = new DeferredCompletion();
            if (!dc)
            {
                // Allocation failed; fall back to inline delivery.
                sink->messageFailed(this, &nakData);
            }
            else
            {
                dc->message = this;
                dc->sink    = this->sink;
                dc->failed  = true;
                dc->nakData = nakData;
                parent->deferredCompletions.insertBack(dc);
            }
        }
        else
        {
            sink->messageFailed(this, &nakData);
        }
    }

    if (from == &parent->splitterDownRequest)
    {
        //
        // Tell the message manager he may begin sending the next message
        //
        parent->transmitAwaitingDownRequests();
    }
    else
    {
        parent->transmitAwaitingUpReplies();
    }
}

void MessageManager::Message::splitterTransmitted(OutgoingTransactionManager * from)
{
    bTransmitted = true;
    MessageManager * parent = this->parent;

    if (from == &parent->splitterDownRequest)
    {
        // Client will busy-waiting for the message to complete, we don't need the countdown timer.
        if (!bBusyWaiting)
        {
            // Start the countdown timer for the reply
            parent->timer->queueCallback(this, "SPLI", DPCD_MESSAGE_REPLY_TIMEOUT);
        }
        // Tell the message manager he may begin sending the next message
        parent->transmitAwaitingDownRequests();
    }
    else    // UpReply
    {
        if (sink)
            sink->messageCompleted(this);           // This is the end for an up reply

        parent->transmitAwaitingUpReplies();
    }

}

// Since transmit DPCD_MESSAGE_REPLY_TIMEOUT time has elapsed.
//   - Let's assume the message was not replied to
void  MessageManager::Message::expired(const void * tag)
{


    NvU64 packedAddr = (((Message*)this)->state.target).pack();
    DP_PRINTF(DP_WARNING, "DP-MM> Message transmit time expired on message %p (ID = %02X, target = " DP_ADDR_FMT ")",
          (Message*)this, ((Message*)this)->requestIdentifier, DP_ADDR_ARGS(packedAddr));
    DP_USED(packedAddr);

    Address::NvU32Buffer addrBuffer;
    dpMemZero(addrBuffer, sizeof(addrBuffer));
    (((Message*)this)->state.target).toNvU32Buffer(addrBuffer);
    NV_DPTRACE_WARNING(MESSAGE_EXPIRED, ((Message*)this)->requestIdentifier, (((Message*)this)->state.target).size(),
                       addrBuffer[0], addrBuffer[1], addrBuffer[2], addrBuffer[3]);

    NakData nakData;
    nakData.reason = NakTimeout;

    MessageManager * parent = this->parent;

    DP_ASSERT(parent);
    if (parent && !parent->isBeingDestroyed)
    {
        parent->awaitingReplyDownRequest.remove(this);
        parent->clearPendingMsg();
        parent->transmitAwaitingDownRequests();
        parent->transmitAwaitingUpReplies();
    }

    if (sink)
    {
        if (!dpRegkeyDatabase.bDisableDeferredSBMCallbacks &&
            parent && parent->sendDepth > 0 && !this->bBusyWaiting)
        {
            DP_PRINTF(DP_INFO,
                      "DP-MM> Deferred messageFailed (timeout) for msg=%p reqId=0x%02X depth=%u",
                      this, this->requestIdentifier, parent->sendDepth);
            DeferredCompletion * dc = new DeferredCompletion();
            if (!dc)
            {
                // Allocation failed; fall back to inline delivery.
                sink->messageFailed(this, &nakData);
            }
            else
            {
                dc->message = this;
                dc->sink    = this->sink;
                dc->failed  = true;
                dc->nakData = nakData;
                parent->deferredCompletions.insertBack(dc);
            }
        }
        else
        {
            sink->messageFailed(this, &nakData);
        }
    }
}

//
//  Enqueue the next message to the splitterDownRequest
//
void MessageManager::transmitAwaitingDownRequests()
{
    if (isBeingDestroyed)
        return;

    for (ListElement * i = notYetSentDownRequest.begin(); i!=notYetSentDownRequest.end(); )
    {
        Message * m = (Message *)i;
        i = i->next;                    // Do this first since we may unlink the current node

        if (awaitingReplyDownRequest.isEmpty())
        {
            //
            //    Set the message number, and unlink from the outgoing queue
            //
            m->encodedMessage.messageNumber = 0;
            m->state.messageNumber = 0;

            notYetSentDownRequest.remove(m);
            awaitingReplyDownRequest.insertBack(m);

            //
            //  This call can cause transmitAwaitingDownRequests to be called again
            //
            bool sent = splitterDownRequest.send(m->encodedMessage, m);
            DP_ASSERT(sent);

            return;
        }
    }
}

//
//  Enqueue the next message to the splitterUpReply
//
void MessageManager::transmitAwaitingUpReplies()
{
    if (isBeingDestroyed)
        return;

    for (ListElement * i = notYetSentUpReply.begin(); i!=notYetSentUpReply.end(); )
    {
        Message * m = (Message *)i;
        i = i->next;                    // Do this first since we may unlink the current node

        notYetSentUpReply.remove(m);

        //
        //  This call can cause transmitAwaitingUpReplies to be called again
        //
        bool sent = splitterUpReply.send(m->encodedMessage, m);
        DP_ASSERT(sent);
    }
}

void MessageManager::postReply(Message * message, Message::MessageEventSink * sink)
{
    if (isBeingDestroyed)
        return;

    post(message, sink, true);
}

void MessageManager::cancelAllByType(unsigned type)
{
    if (isBeingDestroyed)
        return;

    for (ListElement * i = notYetSentDownRequest.begin(); i!=notYetSentDownRequest.end(); )
    {
        Message * m = (Message *)i;
        i = i->next;

        if (m->requestIdentifier == type)
        {
            purgeDeferredForMessage(m);
            notYetSentDownRequest.remove(m);
        }
    }

    for (ListElement * i = awaitingReplyDownRequest.begin(); i!=awaitingReplyDownRequest.end(); )
    {
        Message * m = (Message *)i;
        i = i->next;

        if (m->requestIdentifier == type)
        {
            purgeDeferredForMessage(m);
            awaitingReplyDownRequest.remove(m);
        }
    }
}

void MessageManager::cancelAll(Message * message)
{
    if (isBeingDestroyed)
        return;

    purgeDeferredForMessage(message);

    for (ListElement * i = notYetSentDownRequest.begin(); i!=notYetSentDownRequest.end(); )
    {
        Message * m = (Message *)i;
        i = i->next;

        if (m == message && m->requestIdentifier == message->requestIdentifier)
            notYetSentDownRequest.remove(m);
    }

    for (ListElement * i = awaitingReplyDownRequest.begin(); i!=awaitingReplyDownRequest.end(); )
    {
        Message * m = (Message *)i;
        i = i->next;

        if (m == message && m->requestIdentifier == message->requestIdentifier)
            awaitingReplyDownRequest.remove(m);
    }
}

void MessageManager::clearSink(Message * message)
{
    if (message)
        message->sink = 0;
}

void MessageManager::post(Message * message, Message::MessageEventSink * sink, bool transmitReply)
{
    DP_ASSERT(!isBeingDestroyed && "You may not post messages in response to a shutdown");
    if (isBeingDestroyed)
        return;

    if (isPaused)
    {
        //
        // The message is not queued, so drop the sink/parent left over from a
        // previous use of this object. Message instances are reused across
        // retries (e.g. BranchDetection::linkAddressMessage), and a stale sink
        // surviving here is what expired() used to virtual-call (bug 6612564).
        //
        message->sink = NULL;
        message->parent = NULL;
        return;
    }

    //
    //  Initialize the fields
    //
    message->sink = sink;
    message->bTransmitted = false;

    //
    //    Queue the message for the outgoing queue.
    //         Later on we'll walk to the queue and make sure
    //         we have at most two outstanding messages PER
    //         target address.  This is how the message
    //         number is decided.
    //

    message->parent = this;
    message->transmitReply = transmitReply;
    if (message->encodedMessage.isBroadcast)
    {
        // if its a broadcast message; the target would be the immediate branch.
        Address addr;
        addr.clear();
        addr.append(0);
        message->state.target = addr;
    }
    else
        message->state.target = message->encodedMessage.address;

    if ( transmitReply )
    {
        notYetSentUpReply.insertBack(message);
        transmitAwaitingUpReplies();
    }
    else
    {
        //
        //   If the list is empty or the incoming message has the least priority possible (DEFAULT priority),
        //   then just add the incoming  message to the back of the list.
        //   Otherwise, find the right location by traversing the list.
        //
        if(message->messagePriority == NV_DP_SBMSG_PRIORITY_LEVEL_DEFAULT || notYetSentDownRequest.isEmpty())
        {
            notYetSentDownRequest.insertBack(message);
        }
        else
        {
            ListElement *tmp = notYetSentDownRequest.last();
            Message *msg = (Message*) notYetSentDownRequest.last();
            while((msg->prev != tmp) && (msg->messagePriority < message->messagePriority))
            {
                msg = (Message*)msg->prev;
            }
            notYetSentDownRequest.insertBefore(msg->next, message);
        }
        transmitAwaitingDownRequests();
    }
}

void MessageManager::onUpRequestReceived(bool status, EncodedMessage * message)
{
    if (isBeingDestroyed)
        return;

    if (!status)
    {
        return;
    }

    //
    //  Broadcast the up-request message to all
    //  the receivers on messageReceivers
    //
    for (ListElement * i = messageReceivers.begin(); i!=messageReceivers.end(); i=i->next)
    {
        MessageReceiver * rcr = (MessageReceiver *)i;
        if (rcr->process((EncodedMessage *)message))
        {
            return;
        }
    }

    // No receiver handled this up request; NAK it per DP spec.
    DP_PRINTF(DP_WARNING, "DP-MM> Unknown upstream request, replying with NAK up reply");
    sendNakForUnknownUpRequest(message);
}

void MessageManager::sendNakForUnknownUpRequest(EncodedMessage * message)
{
    BitStreamReader reader(&message->buffer, 0, message->buffer.length * 8);

    reader.readOrDefault(1, 0);
    unsigned reqId = reader.readOrDefault(7, 0);

    if (nakUpReply)
    {
        nakUpReply->clear();
        delete nakUpReply;
    }

    // 19-byte NAK reply: zero GUID (source has no sideband GUID) +
    // NakBadParam ("invalid request syntax") + 0 data.
    nakUpReply = new GenericUpReplyMessage(message->address, reqId,
                                           true         /* bReplyIsNack */,
                                           true         /* bBroadcast */,
                                           false        /* bPath */,
                                           NULL         /* nakGuid = zero GUID */,
                                           NakBadParam  /* NAK_Reason */,
                                           0            /* NAK_Data */);
    if (!nakUpReply)
    {
        // Allocation failed; drop the NAK rather than deref a NULL Message in post().
        DP_PRINTF(DP_ERROR, "DP-MM> Failed to allocate NAK up reply; dropping unknown up-request");
        return;
    }

    postReply(nakUpReply, &nakUpReplyEvtSink);
}


void MessageManager::onDownReplyReceived(bool status, EncodedMessage * message)
{
    if (isBeingDestroyed)
        return;

    if (!status)
    {
        return;
    }

    //
    //  Broadcast the down-request message to all
    //  the receivers on awaitingReplyDownRequest
    //
    for (ListElement * i = awaitingReplyDownRequest.begin(); i!=awaitingReplyDownRequest.end(); i=i->next)
    {
        Message * messageAwaitingReply = (Message *)i;

        if( messageAwaitingReply->state.target == message->address &&
            messageAwaitingReply->state.messageNumber == message->messageNumber)
        {
            awaitingReplyDownRequest.remove(messageAwaitingReply);
            if (messageAwaitingReply->parseResponse(message) == ParseResponseWrong)
            {
                //
                // parseResponse() returns ParseResposeWrong when 'Request_Identifier' of down request
                // message and down reply message are mis-matched. So insert message in waiting queue
                // and wait for correct down reply message.
                //
                awaitingReplyDownRequest.insertBack(messageAwaitingReply);
            }

            goto nextMessage;
        }
    }

    DP_PRINTF(DP_WARNING, "DPMM> Warning: Unmatched reply message");
nextMessage:
    transmitAwaitingUpReplies();
    transmitAwaitingDownRequests();
}

MessageManager::~MessageManager()
{
    // This causes any posts they may attempt to do to fail
    isBeingDestroyed = true;

    //
    // The message manager should not be shut down until
    // all outgoing messages are in the cancelled state
    //
    NakData nakUndef;
    nakUndef.reason = NakUndefined;

    while (!notYetSentDownRequest.isEmpty())
    {
        Message * m = (Message *)notYetSentDownRequest.front();
        notYetSentDownRequest.remove(m);
        purgeDeferredForMessage(m);
        m->parent = 0;
        if (m->sink)
            m->sink->messageFailed(m, &nakUndef);
    }
    if (!notYetSentDownRequest.isEmpty())
    {

        for (ListElement * i = notYetSentDownRequest.begin(); i!=notYetSentDownRequest.end(); )
        {
            ListElement * next = i->next;
            DP_PRINTF(DP_WARNING, "Down request message type 0x%x client is not cleaning up.", ((Message *)i)->requestIdentifier);
            i = next;
        }
    }

    while (!notYetSentUpReply.isEmpty())
    {
        Message * m = (Message *)notYetSentUpReply.front();
        notYetSentUpReply.remove(m);
        purgeDeferredForMessage(m);
        m->parent = 0;
        if (m->sink)
            m->sink->messageFailed(m, &nakUndef);
    }
    if (!notYetSentUpReply.isEmpty())
    {

        for (ListElement * i = notYetSentUpReply.begin(); i!=notYetSentUpReply.end(); )
        {
            ListElement * next = i->next;
            DP_PRINTF(DP_WARNING, "Up reply message type 0x%x client is not cleaning up.", ((Message *)i)->requestIdentifier);
            i = next;
        }
    }

    while (!awaitingReplyDownRequest.isEmpty())
    {
        Message * m = (Message *)awaitingReplyDownRequest.front();
        awaitingReplyDownRequest.remove(m);
        purgeDeferredForMessage(m);
        m->parent = 0;
        if (m->sink)
            m->sink->messageFailed(m, &nakUndef);
    }
    if (!awaitingReplyDownRequest.isEmpty())
    {

        for (ListElement * i = awaitingReplyDownRequest.begin(); i!=awaitingReplyDownRequest.end(); )
        {
            ListElement * next = i->next;
            DP_PRINTF(DP_WARNING, "Down request message type 0x%x client is not cleaning up.", ((Message *)i)->requestIdentifier);
            i = next;
        }
    }

    if (!deferredCompletions.isEmpty())
    {
        DP_PRINTF(DP_WARNING, "DP-MM> Destroying with %u deferred entries",
                  deferredCompletions.size());
    }
    while (!deferredCompletions.isEmpty())
    {
        ListElement * e = deferredCompletions.front();
        deferredCompletions.remove(e);
        delete (DeferredCompletion *)e;
    }

    // Do not reclaim the memory of our registered receivers
    while (!messageReceivers.isEmpty())
        messageReceivers.remove(messageReceivers.front());

    if (nakUpReply)
    {
        nakUpReply->clear();
        delete nakUpReply;
        nakUpReply = NULL;
    }
}

ParseResponseStatus MessageManager::Message::parseResponse(EncodedMessage * message)
{
    BitStreamReader reader(&message->buffer, 0, message->buffer.length*8);

    // Read ReplyType
    bool replyNacked =  !!reader.readOrDefault(1, true);

    // Read RequestIdentifier
    unsigned requestId = reader.readOrDefault(7, 0);
    if (requestId != requestIdentifier)
    {
        DP_PRINTF(DP_NOTICE, "DP-MM> Requested = %x Received = %x", requestId, requestIdentifier);
        DP_ASSERT(0 && "Reply type doesn't match");
        return ParseResponseWrong;
    }

    if (replyNacked)
    {
        NakData nakData;

        // failure handler will parse the NAK response and do the required action
        if (DisplayPort::extractGUID(&reader, &nakData.guid) == false)
        {
            DP_ASSERT(0 && "Invalid GUID in NAK");
        }

        nakData.reason = (NakReason)reader.readOrDefault(8, 0);
        nakData.nak_data = reader.readOrDefault(8, 0);

        // call specific handler after parsing.
        parent->timer->cancelCallbacks(this);

        MessageManager * parent = this->parent;

        if (sink)
        {
            if (!dpRegkeyDatabase.bDisableDeferredSBMCallbacks &&
                parent->sendDepth > 0 && !this->bBusyWaiting)
            {
                DP_PRINTF(DP_INFO,
                          "DP-MM> Deferred messageFailed (NAK reason=%u) for msg=%p reqId=0x%02X depth=%u",
                          nakData.reason, this, this->requestIdentifier, parent->sendDepth);
                DeferredCompletion * dc = new DeferredCompletion();
                if (!dc)
                {
                    // Allocation failed; fall back to inline delivery.
                    sink->messageFailed(this, &nakData);
                }
                else
                {
                    dc->message = this;
                    dc->sink    = this->sink;
                    dc->failed  = true;
                    dc->nakData = nakData;
                    parent->deferredCompletions.insertBack(dc);
                }
            }
            else
            {
                sink->messageFailed(this, &nakData);
            }
        }

        parent->transmitAwaitingDownRequests();

        return ParseResponseSuccess;
    }

    ParseResponseStatus parseResult = parseResponseAck(message, &reader);

    if (parseResult == ParseResponseSuccess)
    {
        parent->timer->cancelCallbacks(this);

        if (this->sink)
        {
            if (!dpRegkeyDatabase.bDisableDeferredSBMCallbacks &&
                parent->sendDepth > 0 && !this->bBusyWaiting)
            {
                DP_PRINTF(DP_INFO,
                          "DP-MM> Deferred messageCompleted for msg=%p reqId=0x%02X depth=%u",
                          this, this->requestIdentifier, parent->sendDepth);
                DeferredCompletion * dc = new DeferredCompletion();
                if (!dc)
                {
                    // Allocation failed; fall back to inline delivery.
                    MessageEventSink * msgSink = this->sink;
                    msgSink->messageCompleted(this);
                }
                else
                {
                    dc->message = this;
                    dc->sink    = this->sink;
                    dc->failed  = false;
                    parent->deferredCompletions.insertBack(dc);
                }
            }
            else
            {
                MessageEventSink * msgSink = this->sink;
                msgSink->messageCompleted(this);
            }
        }
    }

    return parseResult;
}

void MessageManager::Message::MessageEventSink::messageFailed(Message * from, NakData * nakData)
{

}

void MessageManager::registerReceiver(MessageReceiver * receiver)
{
    messageReceivers.insertBack(receiver);
}


bool MessageManager::MessageReceiver::process(EncodedMessage * message)
{
    BitStreamReader reader(&message->buffer, 0, message->buffer.length*8);

    // Read RequestIdentifier
    reader.readOrDefault(1, 0);
    unsigned reqId = reader.readOrDefault(7, 0);

    if (reqId != this->getRequestId())
    {
        //
        // This receiver is not meant for this message;
        // let the next in the queue handle it.
        //
        return false;
    }

    this->address = message->address;

    // processByType should parse the request, create a response and queue it if needed
    bool status = processByType(message, &reader);
    if (!status)
    {
        //
        // if we are here; we could get a receiver to handle the request
        // but something else went wrong.
        //
        DP_ASSERT(0);
    }

    return  true;
}
